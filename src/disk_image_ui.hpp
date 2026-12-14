#include "native_ui.hpp"
#include "waymark_local.hpp"
#include "drive_health_ui.hpp"
#include "disk_inventory_native.hpp"
#include "waydisk_snapshot_record.hpp"
#include "network_catalog_paths.hpp"
#include "image_naming.hpp"
#include "image_catalogue.hpp"
#include "home_model.hpp"
#include "tool_links.hpp"
#include "bench_log.hpp"
#include "legacy_registry.hpp"
#include "atomic_text_save.hpp"
#include "report_privacy.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <dbt.h>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"uuid.lib")
#pragma comment(lib,"cfgmgr32.lib")
namespace {
using namespace image;static const wchar_t*const toolTitle=L"Waymark - WayDisk",*const dialogTitle=L"WayDisk"; /* window title / dialog captions (the tool name) */
struct Job {std::atomic<bool>cancel{false},done{false};Progress progress;Result result;Handle reportFolder;std::wstring captureOptions;std::thread worker;ULONGLONG started=0;};
static std::unique_ptr<Job>job;
static HWND sourceBox,destinationBox,diskCombo,statusBox,destinationLabel,heading,subtitle,sourceLabel;
static std::vector<physical::Disk> hardwareDisks;
static std::shared_ptr<physical::Reviewed> reviewedClone;
static HWND verifyBox,layoutTop,imagesList,eraseBox,zeroBox,compressionLabel,intelligentBox,commentBox,groupImages,groupDisks,mapBox,skipBox,liveBox,targetCombo,nameBox,patternBox,nameLabel,patternLabel,namingHelp;
static std::wstring imageRunId,namingFolder=image_naming::defaultFolder(),savedImageDestination,savedVerifyReference,autoNamed;
static bool namingValid=false,namingEdit=false,manualSaveFolder=false;
static HWND actionFooter;static int actionFooterTop=0;
static const wchar_t*levelName(int l){return l==wimg::NoCompression?L"none":l==wimg::Low?L"low":l==wimg::High?L"high":L"medium";}
static int comboIndex(int level){for(int i=0;i<int(std::size(wimg::Levels));++i)if(wimg::Levels[i]==level)return i;return 2;}
static HWND levelButtons[4],levelNote; // the four steps; the hidden compression box keeps the choice
static void showLevel();
static int selectedCompression=comboIndex(wimg::Medium);
static int chosenLevel(){return wimg::Levels[selectedCompression];}
static bool pinnedAction(HWND c){if(c==actionFooter)return true;for(int id:{108,106,105,109,148,143,149,162,166,147,142})if(GetDlgCtrlID(c)==id)return true;return false;}
static int displayedMode=-1;static int imageScroll=0,imageContentHeight=0,imageGlide=0;static bool imageLayingOut=false,imageGliding=false;static home::Wheel imageWheel;
static void imageStop(HWND w){KillTimer(w,23);imageGliding=false;}
static LRESULT CALLBACK imageFocusProc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_SETFOCUS)PostMessageW(GetParent(w),WM_APP+8,0,LPARAM(w));if(m==WM_NCDESTROY)RemoveWindowSubclass(w,imageFocusProc,22);return DefSubclassProc(w,m,a,b);}
static std::vector<physical::Disk> (*readHardware)()=physical::inventory;
static std::wstring review,report;
static std::shared_ptr<Handle> reviewedSource;
static std::wstring text(HWND h){int n=GetWindowTextLengthW(h);std::wstring s(n+1,L'\0');GetWindowTextW(h,s.data(),n+1);s.resize(n);return s;}
// Status: a coloured banner (tone, one headline) above the details box. Access-denied reasons end in
// "Run Waymark as administrator"; the banner then offers the restart through the normal UAC prompt.
enum {toneInfo,toneGood,toneWarn,toneBad};
static int statusLevel=toneInfo;static std::wstring statusHeadline;static HWND banner,fixButton,progressCard,stepper;static bool fixWanted=false,fixRelease=false,releaseNext=false;static int bannerX=0,bannerY=0,bannerW=0;
static bool statusInline=false; /* image-list pages show a one-line status in the banner instead of a card of its own */
static bool bannerBody=false;static int bannerH=44; /* disk pages draw the status detail inside the banner, under the headline */
static void showBannerText(){const std::wstring body=text(statusBox);SetWindowTextW(banner,(statusInline&&!body.empty()&&body.find(L'\n')==std::wstring::npos?statusHeadline+L" - "+body:statusHeadline).c_str());InvalidateRect(banner,nullptr,FALSE);}
static void placeBanner(){ui::place(banner,bannerX,bannerY,std::max(40,bannerW-(fixWanted?220:0)),bannerH);if(fixWanted)ui::place(fixButton,bannerX+bannerW-212,bannerY+4,212,36);}
static void status(int level,const std::wstring&headline,const std::wstring&body=L""){statusLevel=level;statusHeadline=headline;SetWindowTextW(statusBox,body.c_str());showBannerText();
 fixRelease=!job&&(headline+body).find(live::releaseHint)!=std::wstring::npos;fixWanted=fixRelease||(!ui::elevated()&&(headline+body).find(L"as administrator")!=std::wstring::npos);
 SetWindowTextW(fixButton,fixRelease?live::releaseHint:L"Restart as administrator");ShowWindow(fixButton,fixWanted?SW_SHOWNA:SW_HIDE);if(bannerW)placeBanner();}
// A job shows a progress view; when it ends, its result view stays until Done.
static bool resultShown=false;static std::wstring lastOutput;
struct Shown {unsigned phase=0;ULONGLONG done=0,total=0,ms=0,read=0;int state=0; /* 0 running, 1 finished, 2 failed or cancelled */};static Shown shown;
static void snapshotJobRow();
// Batch work: the card number for {SEQ}, the folder being verified, and what the last job wrote about itself.
static unsigned captureSequence=1;static std::vector<std::wstring> batch;static size_t batchAt=0;static int batchOk=0,batchBad=0,batchHashed=0,batchNotRun=0;static std::wstring batchLines,imageFilter,jobImage,lastSha;
static bool exportNext=false,jobExport=false;
static physical::Disk jobDisk;static bool jobHasDisk=false;static DWORD jobTarget=MAXDWORD;static std::string jobIdentity;static HWND searchBox;
static EXECUTION_STATE(WINAPI*keepAwake)(EXECUTION_STATE)=SetThreadExecutionState; // tests record the request instead
static void devicesChanged(HWND w);static void pickNewest();
static void imageLayout(HWND w);
static void listOffline(HWND w,bool hotplug=false);
struct HardwareScan {std::thread worker;std::atomic<bool> done{false};std::vector<physical::Disk> disks;std::wstring error;int mode=0;bool hotplug=false;};
static std::unique_ptr<HardwareScan> hardwareScan;
static bool hardwareAgain=false,hardwareHotplug=false,hardwareClosing=false;
static bool hardwareMode();
static void showHardwareSelection(HWND w);
static void refreshImages();
static void setRestoreStep(HWND w,int step);
// Restore is two steps, like Macrium: 0 pick an image in the explorer, 1 choose the destination and preview.
static int restoreStep=0;static HWND partsBox,growBox,partsList,verifyRestoreBox;
static bool inPlace(){return SendMessageW(partsBox,BM_GETCHECK,0,0)==BST_CHECKED;}
static const wchar_t*restoreAction(){return inPlace()?L"Restore the ticked partitions":L"Overwrite disk and restore";}
constexpr int Operations=5; // copy, capture, verify, clone, restore
static HICON operationIcons[Operations]{};
static bool ownedOperationIcon[Operations]{};
static physical::Disk captureDisk;
static std::vector<live::Volume> captureVolumes;
static std::wstring captureDescription;
// 0 keep the destination's other contents, 1 erase its old partitions, 2 also write zeros everywhere.
static int eraseLevel(){return SendMessageW(eraseBox,BM_GETCHECK,0,0)!=BST_CHECKED?0:SendMessageW(zeroBox,BM_GETCHECK,0,0)==BST_CHECKED?2:1;}
// Layout of the image chosen for Restore, read when the path changes (preview only; nothing is written).
static std::vector<physical::Part> imageParts,partRows;
static void fillParts(const std::vector<physical::Part>& fresh,bool tick);
static std::vector<size_t> tickedParts(){std::vector<size_t> chosen;for(int i=0;i<ListView_GetItemCount(partsList);++i)if(ListView_GetCheckState(partsList,i))chosen.push_back(size_t(i));return chosen;}static uint64_t imageBytes=0;static std::wstring imageLayoutPath,imageTitle;
static std::vector<wimg::PartRecord> captureParts;
static physical::Part fromRecord(const wimg::PartRecord&r){physical::Part p;p.start=r.start;p.length=r.length;p.used=r.used;p.number=r.number;p.active=(r.flags&1)!=0;p.kind=std::wstring(r.kind,wcsnlen(r.kind,12));p.fs=std::wstring(r.fs,wcsnlen(r.fs,12));p.label=std::wstring(r.label,wcsnlen(r.label,34));p.letter=std::wstring(r.letter,wcsnlen(r.letter,4));return p;}
static wimg::PartRecord toRecord(const physical::Part&p){wimg::PartRecord r{};r.start=p.start;r.length=p.length;r.used=p.used;r.number=p.number;r.flags=p.active?1:0;wcsncpy_s(r.kind,p.kind.c_str(),_TRUNCATE);wcsncpy_s(r.fs,p.fs.c_str(),_TRUNCATE);return r;}
static bool imageHasReference=false;
static void loadImageLayout(const std::wstring&path){if(path==imageLayoutPath)return;imageLayoutPath=path;imageParts.clear();imageBytes=0;imageTitle.clear();imageHasReference=false;
 try{Handle f(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));if(!f.valid())return;auto name=fs::path(path).filename().wstring();wimg::Summary info;
  if(wimg::summary(wimg::fileReader(f.h),wimg::fileSize(f.h),info)){imageHasReference=true;imageBytes=info.header.diskBytes;for(uint32_t i=0;i<info.header.partCount;++i)imageParts.push_back(fromRecord(info.header.parts[i]));std::wstring comment(info.header.comment,wcsnlen(info.header.comment,256));
   imageTitle=name+L"   captured "+capturedAt(info.header.created)+L"   "+sizeLabel(imageBytes)+(comment.empty()?L"":L"   "+comment);
   if(imageParts.empty())if(auto r=wimg::open(f.h))imageParts=physical::layoutParts([&](uint64_t o,void*p,size_t n){return r->read(o,p,n);},r->header.sectorBytes,imageBytes);}
  else{imageHasReference=!readSidecar(path).empty();imageBytes=wimg::fileSize(f.h);imageTitle=name+L"   raw image   "+sizeLabel(imageBytes);physical::Aligned buffer;imageParts=physical::layoutParts([&](uint64_t o,void*p,size_t n){return physical::transfer(f.h,buffer,o,p,n,false);},512,imageBytes);}}catch(const std::exception&){imageParts.clear();}}
static const GUID diskInterface={0x53f56307,0xb6bf,0x11d0,{0x94,0xf2,0x00,0xa0,0xc9,0x1e,0xfb,0x8b}}; // GUID_DEVINTERFACE_DISK
// Only a captured card or USB disk is offered for ejection: never a fixed disk or the Windows disk.
static bool ejectable(const physical::Disk&d){return (d.bus==L"USB"||d.bus==L"SD"||d.bus==L"MMC")&&d.osKnown&&!d.state.running;}
// True when disk `number` is still the disk the job used: Windows hands a freed number to the next disk connected, so a
// swapped card or drive must never be ejected or opened in its place. Compared by the raw hardware identity the inventory pinned (a missing serial reads "unavailable", so serial and model alone can match two disks).
static bool sameDisk(DWORD number,const std::string&identity){if(identity.empty())return false;const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(number);
 Handle h(CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));if(!h.valid())return false;
 try{return physical::inspect(h.h,path,false,true).state.identity==identity;}catch(...){return false;}}
// Asks Windows to eject the disk with this number (safe removal); returns an empty string or the reason it refused.
static std::wstring ejectDisk(DWORD number){HDEVINFO set=SetupDiGetClassDevsW(&diskInterface,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);if(set==INVALID_HANDLE_VALUE)return L"Windows did not list the disks.";std::wstring why=L"The card is no longer connected.";
 SP_DEVICE_INTERFACE_DATA item{sizeof(item)};for(DWORD i=0;SetupDiEnumDeviceInterfaces(set,nullptr,&diskInterface,i,&item);++i){DWORD bytes=0;SetupDiGetDeviceInterfaceDetailW(set,&item,nullptr,0,&bytes,nullptr);std::vector<BYTE> buffer(bytes);auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());detail->cbSize=sizeof(*detail);SP_DEVINFO_DATA device{sizeof(device)};
  if(!bytes||!SetupDiGetDeviceInterfaceDetailW(set,&item,detail,bytes,nullptr,&device))continue;DWORD found=MAXDWORD;
  {Handle h(CreateFileW(detail->DevicePath,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));STORAGE_DEVICE_NUMBER n{};DWORD got=0;if(h.valid()&&DeviceIoControl(h.h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&n,sizeof(n),&got,nullptr))found=n.DeviceNumber;} // closed before the eject request
  if(found!=number)continue;PNP_VETO_TYPE veto=PNP_VetoTypeUnknown;wchar_t name[MAX_PATH]{};
  why=CM_Request_Device_EjectW(device.DevInst,&veto,name,MAX_PATH,0)==CR_SUCCESS&&veto==PNP_VetoTypeUnknown?L"":(L"Windows refused (veto "+std::to_wstring(int(veto))+(name[0]?std::wstring(L": ")+name:L"")+L"). Close windows and programs that use the card, then try again.");break;}
 SetupDiDestroyDeviceInfoList(set);return why;}
static int operation=1; // Capture first: the most common job
static int mode(){return operation;}
static bool hardwareMode(){return mode()==1||mode()==3||mode()==4;}
// "--mode capture|verify|clone|restore" (Home's direct links) picks the starting page; an unknown name keeps the default.
static int modeFromName(const wchar_t* name,int fallback){static const wchar_t* names[]={L"",L"capture",L"verify",L"clone",L"restore"};for(int i=1;i<Operations;++i)if(!_wcsicmp(name,names[i]))return i;return fallback;}
// Capture and Clone keep their start button in the page (top right of a card), so it is painted with the page and scrolls with it; the other modes keep the pinned footer.
// Capture always reads mounted disks (an SD card in a reader is mounted); clone asks first.
static bool liveMode(){return operation==1||(operation==3&&SendMessageW(liveBox,BM_GETCHECK,0,0)==BST_CHECKED);}
// Live capture/clone accepts a mounted or running source; everything else needs an offline one.
static std::wstring sourceReason(const physical::Disk&d){return liveMode()?physical::liveSourceUnavailable(d):physical::sourceUnavailable(d);}
static HWND edit(HWND w,int id,bool multi=false){auto c=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|(multi?ES_MULTILINE|ES_READONLY|WS_VSCROLL:ES_AUTOHSCROLL),0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)ui::body,FALSE);if(multi){ui::modern(c);ui::plain(c);}else ui::field(c);return c;}
// A destination is always written offline; Live never applies to it.
// The card shows what a technician checks (serial, drive letters); the hardware ID stays in the report.
static std::wstring identityLine(const physical::Disk&d){return L"Serial "+d.serial+L"     Mounted as "+(d.mounts.empty()?L"-":d.mounts);}
static std::wstring targetReason(const physical::Disk&t){std::wstring why=t.issue;auto add=[&](const wchar_t*m){if(!why.empty())why+=L" ";why+=m;};
 if(!t.osKnown||t.state.running)add(L"This is the running Windows disk and can never be a destination.");
 if(t.state.readOnly)add(L"The disk is read-only.");if(!t.rawReadable)add((L"Waymark cannot open this disk (Windows error "+std::to_wstring(t.rawReadError)+L"). Run Waymark as administrator.").c_str());return why;}
// Start runs the checks itself; for verify and the restore image step it only needs a chosen image.
static void resetReview(HWND w){reviewedSource.reset();reviewedClone.reset();if(mode()==2)EnableWindow(GetDlgItem(w,105),GetWindowTextLengthW(sourceBox)>0);if(mode()==4&&restoreStep==0)EnableWindow(GetDlgItem(w,136),GetWindowTextLengthW(sourceBox)>0);}
static bool namingMode(){return mode()==1;}
static fs::path existingDestinationAncestor(fs::path parent){
 for(;;){DWORD attributes=GetFileAttributesW(parent.c_str());if(attributes!=INVALID_FILE_ATTRIBUTES){diskclone::need((attributes&FILE_ATTRIBUTE_DIRECTORY)!=0,"Destination parent is not a directory.");return parent;}DWORD error=GetLastError();diskclone::need(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND,"Cannot inspect the destination parent directory.");auto next=parent.parent_path();diskclone::need(!next.empty()&&next!=parent,"No accessible existing destination ancestor.");parent=next;}
}
// The Name box, or when it is empty the selected disk's model ("Disk" when none is selected), so a card is named after the card.
static std::wstring imageName(){return text(nameBox);} // empty: the file is just the image number
static void applyImageNaming(HWND w,bool regenerate){
 resetReview(w);try{SYSTEMTIME now{};GetLocalTime(&now);auto filename=image_naming::filename(imageRunId,imageName(),text(patternBox),now,captureSequence);
  if(regenerate||text(destinationBox).empty()){filename=image_naming::unique(filename,[](const std::wstring&f){return GetFileAttributesW((fs::path(namingFolder)/f).c_str())!=INVALID_FILE_ATTRIBUTES;});auto path=(fs::path(namingFolder)/filename).wstring();autoNamed=path;diskclone::need(normalFilePath(fullPath(path)),"Generated destination must be an ordinary image path.");namingEdit=true;SetWindowTextW(destinationBox,path.c_str());namingEdit=false;savedImageDestination=path;}
  namingValid=true;SetWindowTextW(namingHelp,L"Tokens: {ID} {NAME} {DATE} {TIME} {SEQ}   |   Saved as a Waymark image (.wimg): compressed, empty space skipped, checksums inside");
  if(mode()==1)showHardwareSelection(w);
 }catch(const std::exception&e){namingEdit=true;SetWindowTextW(destinationBox,L"");namingEdit=false;namingValid=false;auto message=L"Invalid image name / pattern: "+physical::wide(e.what());SetWindowTextW(namingHelp,message.c_str());status(toneBad,L"Fix the image name or pattern",message);EnableWindow(GetDlgItem(w,105),FALSE);}
}
static void verifyStatus(){const auto path=text(sourceBox);status(toneInfo,path.empty()?L"Choose an image to check":L"Ready to verify "+fs::path(path).filename().wstring(),L"Waymark images (.wimg) carry their own checksums, so no reference is needed. For a raw image, enter its known SHA-256 to get a pass or fail; without one you get its fingerprint.");}
static void modeChanged(HWND w){if(displayedMode==1)savedImageDestination=text(destinationBox);else if(displayedMode==2)savedVerifyReference=text(destinationBox);resetReview(w);hardwareDisks.clear();SendMessageW(diskCombo,CB_RESETCONTENT,0,0);SendMessageW(targetCombo,CB_RESETCONTENT,0,0);bool capture=mode()==1||mode()==3,verify=mode()==2,cloning=mode()==3,restoring=mode()==4,erasing=cloning||restoring;
 if(displayedMode!=mode()){imageStop(w);imageScroll=0;for(auto box:{liveBox,skipBox,eraseBox,zeroBox,partsBox,growBox})SendMessageW(box,BM_SETCHECK,BST_UNCHECKED,0);EnableWindow(eraseBox,TRUE);EnableWindow(growBox,TRUE);SendMessageW(intelligentBox,BM_SETCHECK,BST_CHECKED,0);SendMessageW(verifyBox,BM_SETCHECK,BST_UNCHECKED,0);selectedCompression=comboIndex(wimg::Medium);showLevel();} // explicit choices per operation; Macrium-style defaults
 static const wchar_t*about[]={L"",L"Save a disk or SD card as a compressed Waymark image (.wimg).",L"Check that an image is intact before you rely on it.",L"Copy one disk onto another. The destination's contents are replaced.",L"Write an image back onto a disk. The destination's contents are replaced."};
 EnableWindow(zeroBox,SendMessageW(eraseBox,BM_GETCHECK,0,0)==BST_CHECKED); // Write zeros is a sub-option of Erase disk
 SetWindowTextW(subtitle,about[mode()]);
 if(capture||physicalPath(text(sourceBox)))SetWindowTextW(sourceBox,L"");SetWindowTextW(sourceLabel,cloning?L"Source disk":capture?L"Disk to capture":L"Existing images");SetWindowTextW(GetDlgItem(w,102),L"Refresh disks");if(capture)EnableWindow(GetDlgItem(w,105),FALSE);for(int i=1;i<Operations;++i){auto b=GetDlgItem(w,120+i);if(i==operation)SetPropW(b,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(b,L"WaymarkPrimary");InvalidateRect(b,nullptr,FALSE);}
 SetWindowTextW(eraseBox,L"Erase disk first (remove its old partitions)");
 SetWindowTextW(zeroBox,L"Also write zeros over the whole disk (slow)");
 SetWindowTextW(destinationLabel,erasing?L"Destination disk":verify?L"Reference SHA-256 (optional)":L"Save image as");
 if(restoring)SetPropW(GetDlgItem(w,105),L"WaymarkDanger",(HANDLE)1);else RemovePropW(GetDlgItem(w,105),L"WaymarkDanger");
 SetWindowTextW(GetDlgItem(w,105),restoring?L"Overwrite disk and restore":verify?L"Verify image":L"Capture image");
 if(cloning){
  SetWindowTextW(GetDlgItem(w,105),L"Clone disk");
  SetPropW(GetDlgItem(w,105),L"WaymarkDanger",(HANDLE)1);
 }
 EnableWindow(GetDlgItem(w,102),capture||restoring);EnableWindow(GetDlgItem(w,104),capture);EnableWindow(GetDlgItem(w,100),!capture);EnableWindow(sourceBox,!capture);EnableWindow(GetDlgItem(w,101),!verify&&!erasing);
 if(cloning)status(toneInfo,L"Choose the source and destination disks",L"The destination's partitions and data are replaced. Tick Live clone to copy a mounted or running disk; otherwise the source must be offline. A smaller destination works when every partition fits. Cancelling or a failure leaves the destination incomplete; there is no rollback.");
 else if(verify)verifyStatus();
 else if(capture)status(toneInfo,L"Choose the disk or SD card to capture",L"A mounted disk has its volumes locked while it is read (close Explorer windows on it first); an in-use NTFS volume, such as the running C:, is read through a VSS snapshot.");
 namingEdit=true;if(namingMode())SetWindowTextW(destinationBox,savedImageDestination.c_str());else if(verify)SetWindowTextW(destinationBox,savedVerifyReference.c_str());namingEdit=false;displayedMode=mode();if(namingMode())applyImageNaming(w,false);
 if(restoring)restoreStep=0;imageLayout(w);if(verify||restoring){refreshImages();if(text(sourceBox).empty())pickNewest();}if(restoring)setRestoreStep(w,0);InvalidateRect(layoutTop,nullptr,FALSE);if((capture||restoring)&&!resultShown)listOffline(w);
}
static void choose(HWND w,bool save){wchar_t path[32768]{};if(save){auto filename=fs::path(text(destinationBox)).filename().wstring();wcsncpy_s(path,filename.c_str(),_TRUNCATE);}OPENFILENAMEW o{sizeof(o)};o.hwndOwner=w;o.lpstrFile=path;o.nMaxFile=32768;o.lpstrFilter=save?L"Waymark image (*.wimg)\0*.wimg\0\0":L"Disk images (*.wimg, *.img, *.raw, *.dd)\0*.wimg;*.img;*.raw;*.dd;*.bin\0All files\0*.*\0\0";o.lpstrDefExt=save?L"wimg":nullptr;o.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?0:OFN_FILEMUSTEXIST);if(save?GetSaveFileNameW(&o):GetOpenFileNameW(&o)){SetWindowTextW(save?destinationBox:sourceBox,path);if(!save&&mode()==2)SetWindowTextW(destinationBox,readSidecar(path).c_str()); /* a new image brings its own reference (or none), not the last image's */resetReview(w);}}
// Test speed: up to 10 s of plain sequential reads from the start of the selected disk, in the background. It gives an
// honest capture time and shows a slow USB port or cable before a long job. Nothing is written.
static std::wstring speedFailure(DWORD error,bool opening){if(opening&&error==ERROR_ACCESS_DENIED)return L"The read speed test needs administrator rights.";
 return std::wstring(opening?L"The disk could not be opened":L"The disk could not be read")+L" (Windows error "+std::to_wstring(error)+L"). Check that it is still connected, then try again.";}
struct SpeedResult {std::string identity;std::wstring message;ULONGLONG bytesPerSecond=0;};
static SpeedResult measuredSpeed;
static std::thread speedWorker;static std::atomic<bool> speedStop{false}; // joined in WM_DESTROY; speedStop ends the reads early
static void testSpeed(HWND w){const auto i=SendMessageW(diskCombo,CB_GETCURSEL,0,0);if(job||i<0||size_t(i)>=hardwareDisks.size())return;const auto path=hardwareDisks[size_t(i)].path;const auto number=hardwareDisks[size_t(i)].state.number;const auto identity=hardwareDisks[size_t(i)].state.identity;
 EnableWindow(GetDlgItem(w,161),FALSE);EnableWindow(GetDlgItem(w,105),FALSE);status(toneInfo,L"Testing read speed...",L"Reading for up to 10 seconds from the start of the disk. Nothing is written.");
 if(speedWorker.joinable())speedWorker.join(); // the last test already posted its result
 speedStop=false;speedWorker=std::thread([w,path,number,identity]{auto result=std::make_unique<SpeedResult>();result->identity=identity;HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
  if(h==INVALID_HANDLE_VALUE)result->message=speedFailure(GetLastError(),true);
  else{const DWORD block=4u<<20;auto*buffer=static_cast<BYTE*>(VirtualAlloc(nullptr,block,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));ULONGLONG read=0;const auto start=GetTickCount64();DWORD got=0;
   while(buffer&&!speedStop&&GetTickCount64()-start<10000&&read<(4ull<<30)&&ReadFile(h,buffer,block,&got,nullptr)&&got)read+=got;const DWORD error=buffer?GetLastError():ERROR_NOT_ENOUGH_MEMORY;const auto ms=GetTickCount64()-start;if(buffer)VirtualFree(buffer,0,MEM_RELEASE);CloseHandle(h);
   result->bytesPerSecond=ms?read*1000/ms:0;
   result->message=ms&&read?L"Disk "+std::to_wstring(number)+L" reads at "+std::to_wstring(read*1000/ms/1000000)+L" MB/s ("+sizeLabel(read)+L" in "+std::to_wstring((ms+500)/1000)+L" s of sequential reads from the start of the disk). Nothing was written.":speedFailure(error?error:ERROR_HANDLE_EOF,false);}
  if(PostMessageW(w,WM_APP+7,number,reinterpret_cast<LPARAM>(result.get())))result.release();});}
// Capture's destination uses the same volume-extents check as preflight.
#ifdef WAYMARK_READ_ONLY_UI
static bool (*captureOnSource)(const fs::path&,DWORD)=+[](const fs::path&,DWORD){return false;};
#else
static constexpr auto captureOnSource=destinationOnSource;
#endif
static bool sameCaptureDisk(const std::wstring& path,DWORD source){
 if(path.empty())return false;
 try{return captureOnSource(existingDestinationAncestor(fs::path(fullPath(path)).parent_path()),source);}
 catch(const std::exception&){return false;} // Preflight still refuses an unknown destination.
}
static DWORD volumeDisk(wchar_t letter){const std::wstring device{L'\\',L'\\',L'.',L'\\',letter,L':'};HANDLE h=CreateFileW(device.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return ~0u;
 STORAGE_DEVICE_NUMBER n{};DWORD got=0;const bool ok=DeviceIoControl(h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&n,sizeof(n),&got,nullptr)!=FALSE;CloseHandle(h);return ok?n.DeviceNumber:~0u;}
struct SaveDrive{std::wstring root;unsigned long long free=0;bool external=false;};
static std::vector<SaveDrive> saveDrives(){
 const auto index=SendMessageW(diskCombo,CB_GETCURSEL,0,0);
 if(index<0||size_t(index)>=hardwareDisks.size())return {};
 const DWORD source=hardwareDisks[size_t(index)].state.number;
 std::vector<SaveDrive> out;DWORD previous=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previous);
 for(wchar_t letter=L'C';letter<=L'Z';++letter){
  const std::wstring root{letter,L':',L'\\'};const auto type=GetDriveTypeW(root.c_str());DWORD flags=0;
  if((type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)||!GetVolumeInformationW(root.c_str(),nullptr,0,nullptr,nullptr,&flags,nullptr,0)||(flags&FILE_READ_ONLY_VOLUME))continue;
  try{if(captureOnSource(root,source))continue;}catch(const std::exception&){continue;}
  ULARGE_INTEGER free{};if(!GetDiskFreeSpaceExW(root.c_str(),&free,nullptr,nullptr)||!free.QuadPart)continue;
  const auto number=volumeDisk(letter);
  const auto disk=std::find_if(hardwareDisks.begin(),hardwareDisks.end(),[number](const auto& d){return d.state.number==number;});
  // The PE RAM drive can report free space but is not a persistent disk.
  if(number==source||disk==hardwareDisks.end())continue;
  const bool external=type==DRIVE_REMOVABLE||disk->bus==L"USB"||disk->bus==L"SD"||disk->bus==L"MMC";
  out.push_back({root,free.QuadPart,external});
 }
 SetThreadErrorMode(previous,nullptr);
 std::stable_sort(out.begin(),out.end(),[](const SaveDrive&a,const SaveDrive&b){
  return a.external!=b.external?a.external:a.free>b.free;
 });
 return out;
}
static void autoDestination(HWND w){
 if(mode()!=1||manualSaveFolder)return;
 const auto drives=saveDrives();
 if(drives.empty())return;
 const auto best=drives.front().root+L"Images";
 if(_wcsicmp(namingFolder.c_str(),best.c_str())){namingFolder=best;applyImageNaming(w,true);}
}
static void choose(HWND w,bool save);
static void chooseSaveDrive(HWND w){const auto drives=saveDrives();HMENU m=CreatePopupMenu();
 for(size_t i=0;i<drives.size();++i){const auto& d=drives[i];wchar_t label[160];swprintf_s(label,L"%sImages   (%.1f GB free%s)",d.root.c_str(),double(d.free)/1e9,d.external?L", external":L"");AppendMenuW(m,MF_STRING,UINT(i+1),label);}
 if(drives.empty())AppendMenuW(m,MF_STRING|MF_GRAYED,0,L"No other drive can take the image: connect one");
 AppendMenuW(m,MF_SEPARATOR,0,nullptr);AppendMenuW(m,MF_STRING,1000,L"Another folder...");RECT r{};GetWindowRect(GetDlgItem(w,101),&r);
 const UINT pick=UINT(TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,0,w,nullptr));DestroyMenu(m);
 if(pick==1000)choose(w,true);else if(pick&&pick<=drives.size()){manualSaveFolder=true;namingFolder=drives[pick-1].root+L"Images";applyImageNaming(w,true);}}
static void followDisk(HWND w){if(namingMode()&&text(nameBox).empty()&&!_wcsicmp(text(destinationBox).c_str(),autoNamed.c_str()))applyImageNaming(w,true);else showHardwareSelection(w);autoDestination(w);}
static void showHardwareSelection(HWND w){if(hardwareMode()&&hardwareScan){EnableWindow(GetDlgItem(w,105),FALSE);if(mode()==3)imageLayout(w);return;}showLevel(); // the estimate follows the chosen disk
 // A drive that reports it is failing: capture with Skip unreadable sectors, so one bad sector does not stop the job.
 if(mode()==1){static bool skipAuto=false;const auto i=SendMessageW(diskCombo,CB_GETCURSEL,0,0);const bool failing=i>=0&&size_t(i)<hardwareDisks.size()&&hardwareDisks[size_t(i)].health.level==2;
  /* the automatic tick belongs to the failing disk: moving to a healthy one takes it back, so a surprise read error still stops the capture */
  if(failing){SendMessageW(skipBox,BM_SETCHECK,BST_CHECKED,0);skipAuto=true;}else if(skipAuto){SendMessageW(skipBox,BM_SETCHECK,BST_UNCHECKED,0);skipAuto=false;}}
 resetReview(w);InvalidateRect(mapBox,nullptr,FALSE);InvalidateRect(layoutTop,nullptr,FALSE);
 if(mode()==4&&restoreStep==0){if(resultShown)return; /* the finished job's result stays until Done; an image list refresh must not replace it */ if(text(sourceBox).empty())status(toneInfo,L"Select an image to restore",L"Pick an image in the list, choose Other image to open one, or drop a .wimg onto this window. Then select Restore.");else status(toneInfo,L"Selected "+fs::path(text(sourceBox)).filename().wstring(),L"Select Restore to choose the destination disk.");return;}
 if(mode()==4){auto t=SendMessageW(targetCombo,CB_GETCURSEL,0,0);bool ready=false;if(t>=0&&size_t(t)<hardwareDisks.size()){auto&d=hardwareDisks[size_t(t)];auto why=targetReason(d);ready=why.empty();if(ready)status(toneGood,L"Destination ready",L"Check the preview, then press "+std::wstring(restoreAction())+L".\r\n"+identityLine(d));else status(toneBad,L"Destination unavailable",why+L"\r\n"+identityLine(d));}
  else status(toneInfo,L"Choose a destination disk to continue.",inPlace()?L"Only the ticked partitions are replaced. Close programs using this disk first.":L"Everything on it is replaced. Waymark locks its partitions while it writes, so close programs using them first.");EnableWindow(GetDlgItem(w,105),ready);return;}
 auto index=SendMessageW(diskCombo,CB_GETCURSEL,0,0);if(index<0||size_t(index)>=hardwareDisks.size()){EnableWindow(GetDlgItem(w,105),FALSE);if(mode()==1)imageLayout(w);return;}
 auto&d=hardwareDisks[size_t(index)];auto reason=sourceReason(d);bool ready=reason.empty()&&(mode()!=1||namingValid);int level=reason.empty()?toneGood:toneBad;
 std::wstring head=reason.empty()?(mode()==1?L"Ready to capture":L"Source ready"):L"Source unavailable",body=reason.empty()&&mode()==1?std::wstring():(reason.empty()?std::wstring(liveMode()?L"Its drives stay usable: a drive in use, like the running Windows, is read from a snapshot taken at Start.":L"The source is offline and is read as is."):reason)+L"\r\n"+identityLine(d); // capture: the disk row and partition bar say the rest
 if(mode()==1)SetWindowTextW(sourceBox,ready?(L"\\\\.\\PhysicalDrive"+std::to_wstring(d.state.number)).c_str():L"");
 if(mode()==3){auto target=SendMessageW(targetCombo,CB_GETCURSEL,0,0);if(target>=0&&size_t(target)<hardwareDisks.size()){auto&t=hardwareDisks[size_t(target)];auto why=targetReason(t);
  if(index==target)why=L"Choose a different disk. The source and destination cannot be the same.";
  if(!why.empty()){head=L"Destination unavailable";level=toneBad;body=why+L"\r\n\r\n"+body;}
  else if(reason.empty())head=L"Ready to clone";
  body+=L"\r\nDestination: "+identityLine(t);ready=ready&&why.empty();}
  else{ready=false;if(reason.empty()){head=L"Choose a destination disk to continue.";level=toneInfo;}else body+=L"\r\nThen choose a destination disk to continue.";}}
 if(mode()==1&&ready&&sameCaptureDisk(text(destinationBox),d.state.number)){
  head=L"Choose a folder on another disk";level=toneWarn;ready=false;
 }
 if(mode()==1&&!namingValid){head=L"Fix the image name or pattern";level=toneBad;body=text(namingHelp)+L"\r\n\r\n"+body;}
 EnableWindow(GetDlgItem(w,105),ready);status(level,head,body);if(mode()==1||mode()==3)imageLayout(w);
}
static void applyHardware(HWND w,std::vector<physical::Disk> disks){
 const auto picked=[](HWND combo){const auto i=SendMessageW(combo,CB_GETCURSEL,0,0);return i>=0&&size_t(i)<hardwareDisks.size()?hardwareDisks[size_t(i)].path:std::wstring();};
 const auto keepSource=picked(diskCombo),keepTarget=picked(targetCombo); /* Refresh and the Live switch keep the disks already chosen */
 resetReview(w);hardwareDisks.clear();SendMessageW(diskCombo,CB_RESETCONTENT,0,0);SendMessageW(targetCombo,CB_RESETCONTENT,0,0);
 try{hardwareDisks=std::move(disks);for(auto&d:hardwareDisks){auto reason=targetReason(d),live=sourceReason(d);auto label=L"Disk "+(d.state.number==MAXDWORD?L"?":std::to_wstring(d.state.number))+L" | "+d.model+L" | "+d.bus+L" | "+physical::capacityLabel(d.state.bytes)+L" | "+physical::wide(d.state.layout)+L" | "+(d.state.offline?L"Offline":L"Online");auto status=[](const std::wstring&why,const wchar_t*ready){return why.empty()?std::wstring(L" | ")+ready:std::wstring(L" | Not available");};SendMessageW(diskCombo,CB_ADDSTRING,0,(LPARAM)(label+status(live,liveMode()?(mode()==1?L"Ready for live capture":L"Ready for live clone"):L"Ready for offline review")).c_str());SendMessageW(targetCombo,CB_ADDSTRING,0,(LPARAM)(label+status(reason,L"Ready for destination review")).c_str());}
  const auto indexOf=[](const std::wstring& path){for(size_t i=0;i<hardwareDisks.size();++i)if(!path.empty()&&hardwareDisks[i].path==path)return int(i);return -1;};
  if(!hardwareDisks.empty()){SendMessageW(diskCombo,CB_SETCURSEL,WPARAM(std::max(0,indexOf(keepSource))),0);if(indexOf(keepTarget)>=0)SendMessageW(targetCombo,CB_SETCURSEL,WPARAM(indexOf(keepTarget)),0);followDisk(w);}else{EnableWindow(GetDlgItem(w,105),FALSE);status(toneWarn,L"No disks found",L"Windows reported no disk device interfaces. Connect the disk or card reader, and it appears here.");if(mode()==3)imageLayout(w);}
 }catch(const std::exception&e){status(toneBad,L"Could not read the disk list",physical::wide(e.what()));EnableWindow(GetDlgItem(w,105),FALSE);}
}
static void listOffline(HWND w,bool hotplug){
 if(!hardwareMode()||job||hardwareClosing)return;
 resetReview(w);EnableWindow(GetDlgItem(w,105),FALSE);
 if(mode()!=4||restoreStep!=0)status(toneInfo,L"Reading disks...");
 if(hardwareScan){hardwareAgain=true;hardwareHotplug|=hotplug;return;}
 try{
  auto scan=std::make_unique<HardwareScan>();scan->mode=mode();scan->hotplug=hotplug;
  scan->worker=std::thread([work=scan.get(),read=readHardware]{
   try{work->disks=read();}catch(const std::exception&e){work->error=physical::wide(e.what());}
   work->done=true;
  });
  hardwareScan=std::move(scan);SetTimer(w,4,40,nullptr);
 }catch(const std::exception&e){status(toneBad,L"Could not read the disk list",physical::wide(e.what()));}
}
static bool refreshChangedParts(const physical::Reviewed&fresh,const std::vector<size_t>&chosen){
 if(physical::sameImageSelection(partRows,fresh.imageParts,chosen))return false;
 imageLayoutPath.clear();loadImageLayout(text(sourceBox));imageParts=fresh.imageParts;imageBytes=fresh.from.state.bytes;
 fillParts(fresh.imageParts,false);InvalidateRect(layoutTop,nullptr,FALSE);InvalidateRect(mapBox,nullptr,FALSE);
 return true;
}
struct CaptureDiscard {std::wstring image;Journal journal;};
struct CaptureStart {
 std::wstring sourceId,device,destination,comment;
 Journal journal;
 int level=wimg::Medium;
 bool freeSpace=false,live=false,skipBad=false,verify=false,resuming=false;
};
static bool captureIsLive(const physical::Disk* disk){return mode()==1&&disk&&!disk->state.offline;}
static bool captureFreeSpace(const physical::Disk* disk,bool preferred){return captureIsLive(disk)&&preferred;}
static bool offerResume(HWND w,CaptureStart& capture,CaptureDiscard& discard);
#ifdef IMAGE_UI_START_TEST
static const physical::Disk* pick(HWND combo);
static std::wstring testCaptureSource;
static fs::path testVerifyFolder;
static bool scratchCapture(const physical::Disk& disk){
 return !testCaptureSource.empty()&&disk.state.offline&&disk.path==testCaptureSource;
}
#endif
static constexpr wchar_t retainedComment[]=L"A resumed image keeps its existing comment.";
static std::wstring captureOutputReview(const CaptureStart& capture,ULONGLONG bytes,ULONGLONG free,bool createFolder){
 return L"\r\nSave as:   "+capture.destination+(createFolder?L"\r\n           (this folder does not exist; you are asked before it is created)":L"")+
  L"\r\nFree space: "+sizeLabel(free)+L" for a "+sizeLabel(bytes)+L" disk"+
  (free<bytes?(capture.freeSpace?L" - compression and skipping free space may help it fit.":L" - every sector is read; the image size depends on compression."):L"")+
  L"\r\nOptions:   compression "+std::wstring(levelName(capture.level))+L", intelligent sector copy "+
  (capture.freeSpace?L"on (free space skipped on NTFS, FAT and exFAT)":L"off (every sector)")+
  (capture.resuming?L"\r\n"+std::wstring(retainedComment):capture.comment.empty()?L"":L", comment: "+capture.comment)+
  (capture.freeSpace?L"\r\nWayDisk may skip paging and hibernation data when it can verify their disk locations. A restore with a cleared hibernation header discards the saved session and starts Windows cold.":L"")+
  (capture.verify?L"\r\nCheck:     the finished image is decoded and compared with the SHA-256 taken while the disk was read":L"\r\nCheck:     Verify after capture is off. Run Verify image before relying on the image.");
}
static bool preflight(HWND w,CaptureStart* captureStart=nullptr,CaptureDiscard* discard=nullptr){
 if(hardwareMode()&&hardwareScan)return false;
 try{if(mode()==3){
   auto source=SendMessageW(diskCombo,CB_GETCURSEL,0,0),target=SendMessageW(targetCombo,CB_GETCURSEL,0,0);
   resetReview(w);diskclone::need(source>=0&&target>=0&&size_t(source)<hardwareDisks.size()&&size_t(target)<hardwareDisks.size(),"Select both source and destination disks.");
   reviewedClone=physical::review(hardwareDisks[size_t(source)],hardwareDisks[size_t(target)],liveMode());reviewedClone->erase=eraseLevel();
   review=(reviewedClone->live?L"SOURCE (live, locked or read through a VSS snapshot):\r\n":L"SOURCE (read only):\r\n")+physical::describe(reviewedClone->from)+(reviewedClone->live?L"\r\n"+live::describe(reviewedClone->volumes):L"")+L"\r\n\r\nDESTINATION (REPLACE EXISTING PARTITIONS / DATA):\r\n"+physical::describe(reviewedClone->to)+L"\r\n\r\n"+(reviewedClone->live&&reviewedClone->erase!=2?std::wstring(L"Source data is copied and read back. WayDisk may skip paging and hibernation data when it can verify their disk locations. Clearing the hibernation header discards the saved session and starts Windows cold on the clone. "):std::wstring(L"All source data will be copied and checked. "))+L"Larger target: partitions retain their sizes; validated GPT backup metadata is relocated. "+(reviewedClone->erase==2?L"Erase disk + write zeros: everything beyond the copied data is overwritten with zeros and read back.":reviewedClone->erase==1?L"Erase disk: the destination's old partitions are removed.":L"Not erased: destination space beyond the copied data keeps its old contents.")+L" The copy may not start Windows. If it stops early, the destination is left incomplete and cannot be rolled back.";
   if(const auto warning=physical::interruptedWriterReview(*reviewedClone);!warning.empty())review+=L"\r\n\r\n"+warning;
   if(reviewedClone->from.state.bytes>reviewedClone->to.state.bytes)review+=L"\r\nDestination is smaller by "+sizeLabel(reviewedClone->from.state.bytes-reviewedClone->to.state.bytes)+L": every partition fits, and the source's trailing unallocated space is left out.";
   status(toneGood,L"Checks passed",review);return true;
  }
  if(mode()==4){
   auto target=SendMessageW(targetCombo,CB_GETCURSEL,0,0);resetReview(w);diskclone::need(target>=0&&size_t(target)<hardwareDisks.size(),"Select the destination disk.");diskclone::need(!text(sourceBox).empty(),"Choose the image file to restore.");
   const bool partial=inPlace();auto checked=physical::reviewRestore(text(sourceBox),hardwareDisks[size_t(target)],partial);auto&r=*checked;r.erase=eraseLevel();
   if(partial){const auto chosen=tickedParts();
    if(refreshChangedParts(r,chosen))throw Failure("The image partition list changed. Check the new layout and tick the partitions again.");
    r.ranges=physical::inPlaceRanges(r.imageParts,r.to.parts,chosen,r.from.state,r.to.state);r.erase=0;
   }else{r.grow=SendMessageW(growBox,BM_GETCHECK,0,0)==BST_CHECKED;r.verifyBeforeWrite=SendMessageW(verifyRestoreBox,BM_GETCHECK,0,0)==BST_CHECKED;}
   if((partial||r.grow||r.verifyBeforeWrite)&&r.expected.empty())throw Failure("This restore requires a recorded SHA-256.");
   reviewedClone=std::move(checked);
   review=L"IMAGE (read only):\r\n"+r.image+(r.imageInfo.empty()?L"":L"\r\n"+r.imageInfo)+L"\r\nSize: "+sizeLabel(r.from.state.bytes)+L" | "+physical::wide(r.from.state.layout)+L" | read with the destination's "+std::to_wstring(r.to.state.logical)+L"-byte sectors";
   if(const auto warning=physical::interruptedWriterReview(r);!warning.empty())review+=L"\r\n\r\n"+warning;
   if(r.verifyBeforeWrite||partial||r.grow||r.rawMbr)review+=L"\r\nWayDisk checks the recorded image SHA-256 before writing to the disk.";
   else if(r.ranges.empty()&&r.expected.empty())review+=L"\r\nRaw image with no .sha256 file: the restore is checked by a double read and a full read-back only.";
   if(!partial&&r.from.state.bytes>r.to.state.bytes)review+=L"\r\nDestination is smaller by "+sizeLabel(r.from.state.bytes-r.to.state.bytes)+L": every partition fits, and the image's trailing unallocated space is left out.";
   if(!r.ranges.empty()){std::wstring which;for(auto&range:r.ranges)for(size_t i=0;i<r.imageParts.size();++i)if(r.imageParts[i].start==range.first)which+=(which.empty()?L"":L", ")+std::to_wstring(i+1)+L" ("+r.imageParts[i].kind+L", "+sizeLabel(r.imageParts[i].length)+L")";
    review+=L"\r\n\r\nDESTINATION:\r\n"+physical::describe(r.to)+L"\r\n\r\nONLY THESE PARTITIONS ARE REPLACED, in place: "+which+L". Each is at the same place and size on the destination. The partition table and the other partitions are not written. Every written byte is read back. The result may not start Windows. If it stops early, those partitions are left incomplete and cannot be rolled back.";status(toneGood,L"Checks passed",review);return true;}
   if(r.grow)review+=L"\r\nAfter the restore, the last partition is grown to fill the disk when it is an NTFS data partition.";
   review+=L"\r\n\r\nDESTINATION (REPLACE EXISTING PARTITIONS / DATA):\r\n"+physical::describe(r.to)+L"\r\n\r\nEvery written byte is read back. Larger target: partitions keep their sizes; GPT backup metadata is relocated. "+(r.erase==2?L"Erase disk + write zeros: everything beyond the image is overwritten with zeros and read back.":r.erase==1?L"Erase disk: the destination's old partitions are removed.":L"Not erased: destination space beyond the image keeps its old contents.")+L" The copy may not start Windows. If it stops early, the destination is left incomplete and cannot be rolled back.";
   status(toneGood,L"Checks passed",review);return true;
  }
  auto src=text(sourceBox),dst=text(destinationBox);bool capture=mode()==1,verify=mode()==2;const physical::Disk* selected=nullptr;if(!verify)diskclone::need(namingValid,"Correct the image name and filename pattern before reviewing.");
  if(capture){auto index=SendMessageW(diskCombo,CB_GETCURSEL,0,0);diskclone::need(index>=0&&size_t(index)<hardwareDisks.size(),"Select a detected hardware source.");selected=&hardwareDisks[size_t(index)];diskclone::need(sourceReason(*selected).empty(),"Selected hardware source is unavailable. See its offline/access status.");src=L"\\\\.\\PhysicalDrive"+std::to_wstring(selected->state.number);SetWindowTextW(sourceBox,src.c_str());}
  if(src.empty())throw Failure("Choose a source first.");if(capture!=physicalPath(src))throw Failure("Source does not match the selected operation.");
  if(!capture&&!normalFilePath(fullPath(src)))throw Failure("Choose an ordinary image file.");
  bool live=captureIsLive(selected);
#ifdef IMAGE_UI_START_TEST
  const bool fixture=capture&&scratchCapture(*selected);
#endif
  Handle h(CreateFileW(capture?selected->path.c_str():src.c_str(),GENERIC_READ,live?FILE_SHARE_READ|FILE_SHARE_WRITE:FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));require(h.valid(),"Source cannot be opened read-only.");ULONGLONG bytes=0;
#ifdef IMAGE_UI_START_TEST
  if(fixture){captureDisk=*selected;bytes=selected->state.bytes;}
  else
#endif
  if(capture){auto current=physical::inspect(h.h,selected->path);diskclone::need(diskclone::same(selected->state,current.state),"Selected source hardware, capacity or layout changed. Refresh and select again.");captureDisk=current;bytes=diskLength(h.h);if(live){physical::Aligned buffer;captureVolumes=live::volumes(current.state.number,current.state.logical,[&](uint64_t off,void*p,size_t n){return physical::transfer(h.h,buffer,off,p,n,false);});}}else{FILE_STANDARD_INFO info{};require(GetFileInformationByHandleEx(h.h,FileStandardInfo,&info,sizeof(info))&&!info.Directory,"Source is not an image file.");bytes=info.EndOfFile.QuadPart;}
  if(capture){captureParts.clear();for(auto&p:selected->parts)captureParts.push_back(toRecord(p));captureDescription=L"Disk "+std::to_wstring(selected->state.number)+L" | "+selected->model+L" | serial "+selected->serial+L" | "+selected->bus+L" | "+physical::capacityLabel(selected->state.bytes)+L" | "+physical::wide(selected->state.layout)+(selected->mounts.empty()?L"":L" | "+selected->mounts);
   review=L"READY TO CAPTURE\r\n\r\nDisk:      "+captureDescription+L"\r\nReading:   "+(selected->state.offline?L"offline disk, read as is":L"mounted volumes are locked while they are read; an in-use NTFS volume is read through a VSS snapshot")+(SendMessageW(skipBox,BM_GETCHECK,0,0)==BST_CHECKED?L"\r\nBad sectors: unreadable sectors are written as zeros and listed in the report":L"\r\nBad sectors: the capture stops at the first unreadable sector");}
  else{review=L"READY TO VERIFY\r\n\r\nImage:     "+src+L"\r\nFile size: "+sizeLabel(bytes);if(auto file=wimg::open(h.h))review+=L"\r\n\r\n"+describeWimg(*file);else review+=L"\r\nFormat:    raw disk image (no checksums inside; only its SHA-256 can be calculated)";}
  if(capture){
   CaptureStart options;options.device=src;options.destination=fullPath(dst);options.live=live;options.level=chosenLevel();
   options.freeSpace=captureFreeSpace(selected,SendMessageW(intelligentBox,BM_GETCHECK,0,0)==BST_CHECKED);
   options.comment=text(commentBox);options.skipBad=SendMessageW(skipBox,BM_GETCHECK,0,0)==BST_CHECKED;
   options.verify=SendMessageW(verifyBox,BM_GETCHECK,0,0)==BST_CHECKED;
   options.sourceId=physical::wide(captureDisk.state.identity)+L"|"+physical::wide(captureDisk.state.layoutIdentity);
   if(discard&&!offerResume(w,options,*discard))return false;
   const auto& path=options.destination;
   if(!normalFilePath(path))throw Failure("Choose a new ordinary destination image filename.");
   if(!isWimgPath(path))throw Failure("Captures are saved as Waymark images: the filename must end in .wimg.");
   image_naming::validateBasename(fs::path(path).filename().wstring());
   if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)throw Failure("Destination already exists. Choose a new filename.");
   auto parent=fs::path(path).parent_path(),ancestor=existingDestinationAncestor(parent);
   ULARGE_INTEGER free{};
   require(GetDiskFreeSpaceExW(ancestor.c_str(),&free,nullptr,nullptr)!=FALSE,"Destination free space is unavailable.");
   if(free.QuadPart<std::min<ULONGLONG>(bytes,64ull<<20))throw Failure("The destination drive is full.");
#ifdef IMAGE_UI_START_TEST
   if(!fixture)
#endif
   separateDestinationVolume(ancestor,captureDisk.state.number);
   review+=captureOutputReview(options,bytes,free.QuadPart,parent!=ancestor);
   wchar_t root[MAX_PATH]{},fsName[32]{};
   if(GetVolumePathNameW(ancestor.c_str(),root,MAX_PATH)&&GetVolumeInformationW(root,nullptr,0,nullptr,nullptr,nullptr,fsName,32)&&
      !_wcsnicmp(fsName,L"FAT",3)&&bytes>(4ull<<30))review+=L"\r\nWARNING:   the destination is "+std::wstring(fsName)+
       L", which cannot hold files over 4 GB. If the image grows past that, the capture fails; save to an NTFS or exFAT drive instead.";
   if(captureStart)*captureStart=std::move(options);
  }else if(!dst.empty()&&(dst.size()!=64||!std::all_of(dst.begin(),dst.end(),[](wchar_t c){return iswxdigit(c)!=0;})))throw Failure("Reference SHA-256 must be 64 hexadecimal characters.");
  else review+=dst.empty()?L"":L"\r\nReference: "+dst+L" (must also match)";
  reviewedSource=std::make_shared<Handle>(h.h);h.h=INVALID_HANDLE_VALUE;
  status(toneGood,L"Checks passed",review);return true;
 }catch(const std::exception&e){resetReview(w);status(toneBad,L"Cannot start yet",physical::wide(e.what()));return false;}
}
static std::wstring duration(ULONGLONG s){wchar_t b[32];if(s>=3600)swprintf_s(b,L"%llu h %02llu m",s/3600,s/60%60);else if(s>=60)swprintf_s(b,L"%llu m %02llu s",s/60,s%60);else swprintf_s(b,L"%llu s",s);return b;}
// "Copying 38% | 18000 / 47000 MB | 412 MB/s | 1 h 12 m left | elapsed 25 m 03 s"
static std::wstring progressLine(unsigned phase,ULONGLONG done,ULONGLONG total,ULONGLONG ms){
 if(phase==5)return L"Locking volumes / creating VSS snapshot | elapsed "+duration(ms/1000);auto line=std::wstring(phase==physical::RestoreSourceVerificationPhase?L"Verifying source image":phase==2?L"Reading / verifying":L"Copying");if(total)line+=L" "+std::to_wstring(done*100/total)+L"%";line+=L" | "+std::to_wstring(done/1000000)+L" / "+std::to_wstring(total/1000000)+L" MB";
 if(ms>=2000&&done){auto rate=done*1000/ms;line+=L" | "+std::to_wstring(rate/1000000)+L" MB/s";if(total>done&&rate)line+=L" | "+duration((total-done)/rate)+L" left";}
 return line+L" | elapsed "+duration(ms/1000);}
static bool closeAfterJob=false;
static void busy(HWND w,bool running){for(int id:{100,101,102,104,108,112,114,115,116,117,118,130,131,132,133,134,136,138,167,168,211,111,120,121,122,123,124,201,202,204,205})EnableWindow(GetDlgItem(w,id),!running);EnableWindow(GetDlgItem(w,106),running);if(running)EnableWindow(GetDlgItem(w,105),FALSE);if(!running)modeChanged(w);}
static bool discardCapture(const CaptureDiscard& pending){
 const auto journal=journalPath(pending.image);
 Journal current;
 if(!readJournal(journal,current)||current.format!=pending.journal.format||current.source!=pending.journal.source||
    current.chunks.size()!=pending.journal.chunks.size()||current.snapshots!=pending.journal.snapshots)return false;
 if(!current.snapshots.empty()&&snapshot_record::access(pending.image,current.source,current.snapshots,false)&&
    !snapshot_record::access(pending.image,current.source,current.snapshots,false,true))return false;
 if(!DeleteFileW(resumePartial(pending.image).c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
 return DeleteFileW(journal.c_str())!=FALSE;
}
static void pinReportFolder(Handle& folder,const std::wstring& imagePath){
 if(imagePath.empty())return;
 try{
  const auto parent=fs::path(imagePath).parent_path();
  pinJournalFolder(folder,parent);
  if(!bench_log::plainHandle(folder.h,bench_log::longPathOf(parent.wstring())))folder.close();
 }catch(const std::exception&){folder.close();}
}
static bool launchImageWorker(HWND w,const std::wstring&src,const std::wstring&dst,bool verify,bool failForTest=false,CaptureDiscard discard={},CaptureStart capture={}){
 try{
  job=std::make_unique<Job>();job->started=GetTickCount64();
#ifdef IMAGE_UI_START_TEST
  if(failForTest)throw std::runtime_error("Injected thread startup failure");
#else
  (void)failForTest;
#endif
  auto pinned=reviewedSource;auto cloneReview=reviewedClone;
  if(mode()==1){
   pinReportFolder(job->reportFolder,dst);
   job->captureOptions=L"Compression: "+std::wstring(levelName(capture.level))+L"\r\nSectors: "+
    (capture.freeSpace?L"free space skipped when verified":L"every sector")+L"\r\n";
   if(capture.resuming)job->captureOptions+=std::wstring(retainedComment)+L"\r\n";
  }else if(mode()==2||mode()==4)pinReportFolder(job->reportFolder,fullPath(src));
  const bool liveCapture=capture.live&&pinned;
  DWORD sector=0;
  if(capture.skipBad&&pinned){
   DISK_GEOMETRY g{};DWORD got=0;
   sector=DeviceIoControl(pinned->h,IOCTL_DISK_GET_DRIVE_GEOMETRY,nullptr,0,&g,sizeof(g),&got,nullptr)?g.BytesPerSector:512;
  }
  const bool removable=captureDisk.bus==L"USB"||captureDisk.bus==L"SD"||captureDisk.bus==L"MMC";
  const bool release=std::exchange(releaseNext,false),exporting=std::exchange(exportNext,false);
  jobExport=exporting;
  job->worker=std::thread([w,src,dst,verify,exporting,capture=std::move(capture),discard=std::move(discard),pinned,cloneReview,liveCapture,sector,removable,release,disk=captureDisk,parts=captureParts]()mutable{
   std::shared_ptr<live::Snapshot> snapshot;std::vector<live::Volume> volumes; // outlives the hooks that read its devices
   Hooks hooks;hooks.description=L"Disk image | "+physical::capacityLabel(disk.state.bytes);hooks.parts=parts;hooks.comment=report_privacy::redact(capture.comment);hooks.compression=capture.level;if(pinned)hooks.reviewedSource=pinned->h;hooks.skipBad=capture.skipBad;hooks.verify=capture.verify;if(sector)hooks.sector=sector;
   hooks.resumable=true;hooks.resume=capture.resuming;hooks.sourceId=capture.sourceId;
   const auto source=resumeSource(capture.sourceId);const auto& reuse=capture.journal.snapshots;std::vector<std::wstring> created,planned; // persistent snapshots of this capture
   // reuseOld: read the interrupted capture's own snapshots again; otherwise new ones are taken.
   auto prepare=[&](bool reuseOld){if(liveCapture){job->progress.phase=5;try{std::vector<diskclone::Frozen> frozen;auto buffer=std::make_shared<physical::Aligned>();std::function<size_t(uint64_t,void*,size_t)> raw=[h=pinned->h,buffer,counted=&job->progress.read](uint64_t off,void*p,size_t n){const auto got=physical::transfer(h,*buffer,off,p,n,false);*counted+=got;return got;};
     diskclone::need(diskclone::same(disk.state,physical::inspect(pinned->h,disk.path).state),"The live source changed. Review again.");
     volumes=live::volumes(disk.state.number,disk.state.logical,raw);
     if(reuseOld)diskclone::need(snapshot_record::access(dst,source,reuse,false),"WayDisk could not verify ownership of the previous capture's snapshots.");
     const auto saveOwnership=[&](const std::vector<std::wstring>& entries){
      if(!snapshot_record::access(dst,source,entries,true))return false;
      planned=entries;return true;
     };
     snapshot=live::take(volumes,frozen,capture.freeSpace?raw:nullptr,removable,release,!removable&&!reuseOld,reuseOld?&reuse:nullptr,&created,saveOwnership);
     if(!planned.empty()&&planned!=created){snapshot_record::access(dst,source,planned,false,true);planned.clear();}
     hooks.snapshots=created;if(capture.freeSpace&&!frozen.empty())hooks.unused=[frozen](uint64_t off,uint64_t n){return diskclone::allFree(frozen,off,n);};auto read=diskclone::snapshotReads(raw,std::move(frozen));
     auto position=std::make_shared<uint64_t>(0);hooks.liveSource=true;hooks.read=[read,position](HANDLE,void*b,DWORD n,DWORD*got){auto r=read(*position,b,n);*position+=r;*got=DWORD(r);return r==n?TRUE:FALSE;};
     hooks.readAt=[read](HANDLE,ULONGLONG off,void*b,DWORD n){return read(off,b,n)==n;};hooks.seek=[position](HANDLE,ULONGLONG off){*position=off;};
    }catch(const std::exception&e){/* Existing snapshots stay available if the resume cannot start. */if(!planned.empty())snapshot_record::access(dst,source,planned,false,true);job->result.error=ERROR_GEN_FAILURE;job->result.message=L"Could not lock or snapshot the source; nothing was written: "+physical::wide(e.what());if(reuseOld)job->result.message+=L"\r\nStart the capture again and choose No to begin a new one.";job->done.store(true);PostMessageW(w,WM_APP+1,0,0);return false;}}return true;};
   if(!prepare(capture.resuming))return;
   if(job->cancel&&!discard.image.empty()){job->result.cancelled=true;job->result.error=ERROR_CANCELLED;job->result.message=L"Cancelled before discarding the interrupted capture.";}
   else if(!discard.image.empty()&&!discardCapture(discard)){job->result.error=ERROR_SHARING_VIOLATION;job->result.message=L"The interrupted capture changed or could not be removed. No new image was started.";}
   else job->result=cloneReview?physical::run(cloneReview,job->cancel,job->progress):exporting?exportVhd(src,job->cancel,job->progress):verify?verifyImage(src,dst,job->cancel,job->progress):copy(src,dst,job->cancel,job->progress,hooks);
   if(job->result.error==ResumeChanged){auto note=job->result.message;hooks.resume=false; // starts over from new snapshots, as Macrium does
    {const Hooks plain;hooks.read=plain.read;hooks.readAt=plain.readAt;hooks.seek=plain.seek;hooks.unused=nullptr;}snapshot.reset();snapshot_record::access(dst,source,created,false,true);created.clear();planned.clear();if(!prepare(false))return;
    job->result=copy(src,dst,job->cancel,job->progress,hooks);job->result.message=note+L"\r\n\r\n"+job->result.message;}
   if(!created.empty()&&(job->result.success||job->result.partial.empty())){hooks=Hooks{};snapshot.reset();if(!snapshot_record::access(dst,source,created,false,true))job->result.message+=L" WayDisk could not remove its saved snapshots.";} // kept only for a resume
   if(liveCapture)job->result.message+=L"\r\n"+live::describe(volumes);
   job->done.store(true);PostMessageW(w,WM_APP+1,0,0);});
  return true;
 }catch(const std::exception&){job.reset();return false;}
}
#ifdef IMAGE_UI_START_TEST
static bool TestImageWorkerStartup(){return !launchImageWorker(nullptr,L"unused",L"unused",false,true)&&!job;}
static bool TestImageWorkerNotification(){if(!launchImageWorker(nullptr,L"",L"",true))return false;job->worker.join();bool ok=job->done.load()&&!job->result.success;job.reset();return ok;}
#endif
// Restore and clone overwrite a disk: a warning dialog, then a second "last check" naming the disk; Cancel is the default in both.
// (A verification checkbox could not be ticked in the running tool on a test PC, so the second step replaces it.) Capture gets a plain Start / Cancel question.
static std::wstring restorePartitionNames(const physical::Reviewed& reviewed){
 std::wstring names;
 for(const auto& part:reviewed.to.parts){
  if(std::find(reviewed.ranges.begin(),reviewed.ranges.end(),std::make_pair(part.start,part.length))==reviewed.ranges.end())continue;
  if(!names.empty())names+=L", ";
  names+=L"partition "+std::to_wstring(part.number);
  if(!part.label.empty())names+=L" ("+part.label+L")";
 }
 return names;
}
static bool confirmStart(HWND w,const std::wstring&details,bool erasing){
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=w;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT|TDF_EXPAND_FOOTER_AREA;c.pszWindowTitle=dialogTitle;
 const bool restoring=mode()==4;std::wstring target,question;if(erasing&&reviewedClone){auto&t=reviewedClone->to;target=L"Disk "+std::to_wstring(t.state.number)+L"  "+t.model+L"  ("+physical::capacityLabel(t.state.bytes)+L", "+t.bus+L", serial "+(t.serial.empty()?L"unavailable":t.serial)+L")";}
 const bool partial=restoring&&reviewedClone&&!reviewedClone->ranges.empty();
 question=erasing?(partial?L"Restore the selected partitions?":restoring?L"Restore the image onto this disk?":L"Clone onto this disk?"):L"Start the capture?";c.pszMainInstruction=question.c_str();c.pszMainIcon=erasing?TD_WARNING_ICON:TD_INFORMATION_ICON;
 std::wstring content;
 if(partial)content=L"Replace "+restorePartitionNames(*reviewedClone)+L" on "+target+L". Other partitions are not written. This cannot be undone.";
 else if(erasing)content=L"Everything on "+target+L" will be replaced. This cannot be undone.";
 else{content=L"The source disk is only read. ";content+=SendMessageW(verifyBox,BM_GETCHECK,0,0)==BST_CHECKED?L"The image is verified after capture.":L"Verify after capture is off.";}
 c.pszContent=content.c_str();
 c.pszExpandedInformation=details.c_str();c.pszExpandedControlText=L"Hide details";c.pszCollapsedControlText=L"Show details";
 const wchar_t*go=erasing?(restoring?restoreAction():L"Overwrite disk and clone"):L"Start capture";TASKDIALOG_BUTTON buttons[]={{100,go},{IDCANCEL,L"Cancel"}};c.pButtons=buttons;c.cButtons=2;c.nDefaultButton=IDCANCEL;
 if(ui::askConfig(c)!=100)return false;if(!erasing)return true;
 const std::wstring last=partial?content:L"Everything on "+target+L" is erased and cannot be recovered.";
 return ui::ask(w,dialogTitle,partial?L"Last check: replace the selected partitions?":L"Last check: erase this disk?",last.c_str(),L"",{100,go},L"Cancel")==100;}
// A job is running: progress view, keep the PC awake, taskbar progress.
static void jobStarted(HWND w){imageStop(w);imageScroll=0;shown=Shown{};resultShown=false;busy(w,true);static const wchar_t*running[]={L"",L"Capturing...",L"Verifying...",L"Cloning...",L"Restoring..."};
 status(toneInfo,running[mode()],review+L"\r\n\r\nSource and destination are checked again before the first write.");imageLayout(w);SetTimer(w,1,200,nullptr);keepAwake(ES_CONTINUOUS|ES_SYSTEM_REQUIRED);progress_card::taskbarProgress(w,0,0,TBPF_INDETERMINATE);}
// In Verify, a selected folder row means every image in that folder.
static std::vector<std::wstring> folderSelection();
// An interrupted capture of the selected disk in the destination folder: resume it (its partial image and snapshots are
// reused), discard it, or stop. Discarding removes its partial image, journal and persistent snapshots.
static bool offerResume(HWND w,CaptureStart& capture,CaptureDiscard& discard){
 discard={};
 const auto folder=fs::path(capture.destination).parent_path().wstring();
 WIN32_FIND_DATAW f{};HANDLE find=FindFirstFileW((folder+L"\\*.waymark-journal").c_str(),&f);if(find==INVALID_HANDLE_VALUE)return true;std::wstring image;Journal j;
 const auto token=resumeSource(capture.sourceId);
 do{Journal candidate;const std::wstring path=folder+L"\\"+f.cFileName;if(readJournal(path,candidate)&&(candidate.source==token||candidate.source==capture.sourceId)&&!candidate.chunks.empty()){image=path.substr(0,path.size()-16);j=candidate;break;}}while(FindNextFileW(find,&f));FindClose(find);
 if(image.empty())return true;
 const auto percent=std::to_wstring(std::min<ULONGLONG>(99,j.chunks.size()*ULONGLONG(Chunk)*100/std::max<ULONGLONG>(1,j.length)));
 // The same task dialog as the Start confirmation, with the two choices as command links.
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=w;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_USE_COMMAND_LINKS|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=dialogTitle;c.pszMainIcon=TD_INFORMATION_ICON;
 const bool unowned=!j.snapshots.empty()&&!snapshot_record::access(image,j.source,j.snapshots,false);
 const bool needsLive=!capture.live&&(j.free||!j.snapshots.empty());
 const bool legacy=j.format<2||j.source!=token||unowned||needsLive;
 c.pszMainInstruction=needsLive?L"Start a new offline capture?":legacy?L"Discard the older interrupted capture?":L"Resume the interrupted capture?";
 const std::wstring content=percent+L"% of this disk was captured into\n"+image+(unowned?L"\nWayDisk could not verify ownership of the saved snapshots. Discard leaves them on disk.":needsLive?L"\nThis capture needs the previous live volume view. Start a new capture to read the disk offline.":legacy?L"\nStart a new capture to keep identifying disk details out of the image.":L"\nA resumed capture keeps the settings it started with: "+std::wstring(levelName(j.compression))+L" compression, free space "+(j.free?L"skipped.":L"included."));c.pszContent=content.c_str();
 TASKDIALOG_BUTTON choices[]={{IDYES,L"Resume the capture\nThe part already captured is read again and compared with the disk first. If the disk has changed, the capture starts over."},{IDNO,L"Start a new capture\nWayDisk discards the interrupted capture and any snapshots it can verify after you confirm Start."}};
 c.pButtons=legacy?choices+1:choices;c.cButtons=legacy?1:2;c.nDefaultButton=IDCANCEL;c.dwCommonButtons=TDCBF_CANCEL_BUTTON;
 const int answer=ui::askConfig(c);if(answer!=IDNO&&(legacy||answer!=IDYES))return false;
 if(answer==IDYES){
  capture.resuming=true;capture.destination=std::move(image);
  capture.level=j.compression;capture.freeSpace=capture.live&&j.free;capture.journal=std::move(j);
  return true;
 }
 discard={std::move(image),std::move(j)};return true;}
// A missing destination folder is created only after the Start confirmation and an explicit Create folder; Cancel leaves nothing behind.
static bool prepareFolder(HWND w,const std::wstring&dst){try{const auto parent=fs::path(fullPath(dst)).parent_path();
 if(GetFileAttributesW(parent.c_str())==INVALID_FILE_ATTRIBUTES){if(ui::ask(w,dialogTitle,L"Create this folder?",parent.c_str(),L"",{IDYES,L"Create folder"},L"Cancel")!=IDYES){resetReview(w);status(toneInfo,L"Nothing was started",L"The destination folder does not exist and was not created.");return false;}fs::create_directories(parent);}
 const DWORD attributes=GetFileAttributesW(parent.c_str());diskclone::need(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY),"Destination folder could not be created.");return true;
 }catch(const std::exception&e){resetReview(w);status(toneBad,L"Cannot prepare the destination folder",L"Nothing was started. "+physical::wide(e.what()));return false;}}
static void start(HWND w){
 if(mode()==4&&restoreStep==0){if(!text(sourceBox).empty())setRestoreStep(w,1);return;}
#ifdef WAYMARK_READ_ONLY_UI
#ifdef IMAGE_UI_START_TEST
 const auto* selected=mode()==1?pick(diskCombo):nullptr;
 const bool fixtureCapture=selected&&scratchCapture(*selected);
 const bool fixtureVerify=mode()==2&&!testVerifyFolder.empty()&&fs::path(text(sourceBox)).parent_path()==testVerifyFolder;
 if(!fixtureCapture&&!fixtureVerify)return;
#else
 (void)w;return;
#endif
#endif
if(hardwareMode()&&hardwareScan)return;
if(mode()==2&&batch.empty()){auto paths=folderSelection();if(!paths.empty()){batch=paths;batchAt=0;batchOk=batchBad=batchHashed=batchNotRun=0;batchLines.clear();SetWindowTextW(sourceBox,batch[0].c_str());}}
if(job)return;
 CaptureStart capture;CaptureDiscard discard;
 if(!preflight(w,&capture,&discard)){if(batchAt==0)batch.clear();return;}
 bool erasing=mode()==3||mode()==4;auto prompt=review+L"\r\n\r\nContinue with this reviewed operation?";if(erasing&&reviewedClone){auto&r=*reviewedClone;prompt=std::wstring(r.live?L"LIVE CLONE: source volumes are locked (or snapshotted with VSS if in use) at Start; later changes on the source are not copied.\r\n":L"")+(r.restore?L"IMAGE: "+r.image:L"SOURCE: Disk "+std::to_wstring(r.from.state.number)+L" | "+r.from.model+L" | serial "+r.from.serial)+L"\r\n\r\nDESTINATION: Disk "+std::to_wstring(r.to.state.number)+L" | "+r.to.model+L" | serial "+r.to.serial+L" | "+r.to.bus+L"\r\nHardware identity: "+r.to.hardwareId+L"\r\nCapacity: "+physical::capacityLabel(r.to.state.bytes)+(r.ranges.empty()?L"\r\n\r\nEXISTING DESTINATION PARTITIONS / DATA WILL BE REPLACED.\r\n":L"\r\n\r\nTHE TICKED PARTITIONS ON THIS DISK WILL BE REPLACED; the others are not written.\r\n")+(!r.ranges.empty()?L"":r.erase==2?L"ERASE DISK + WRITE ZEROS: the rest of the destination is overwritten with zeros (slow).":r.erase==1?L"ERASE DISK: the destination's old partitions are removed.":L"Space beyond the copied data is not erased.")+L"\r\nCancellation/failure leaves it incomplete. There is no rollback.\r\n\r\n"+(r.restore?(r.ranges.empty()?L"Restore the image to this destination?":L"Restore the selected partitions?"):L"Erase this specific destination and clone the reviewed source?")+((r.verifyBeforeWrite||!r.ranges.empty()||r.grow||r.rawMbr)?L"\r\n\r\nWayDisk will verify the image SHA-256 before writing to the destination.":L"");}
 if(erasing&&reviewedClone){
  if(const auto warning=physical::interruptedWriterReview(*reviewedClone);!warning.empty())prompt+=L"\r\n\r\n"+warning;
 }
 if(mode()==3&&reviewedClone&&reviewedClone->live&&reviewedClone->erase!=2)prompt+=L"\r\nIf WayDisk clears the hibernation header, Windows starts cold and discards the saved session.";if(mode()!=2){if(mode()==4){restoreStep=2;InvalidateRect(stepper,nullptr,FALSE);UpdateWindow(stepper);}const bool go=confirmStart(w,prompt,erasing);if(mode()==4){restoreStep=1;InvalidateRect(stepper,nullptr,FALSE);}if(!go)return;}
 auto src=mode()==1?capture.device:text(sourceBox),dst=mode()==1?capture.destination:text(destinationBox);bool verify=mode()==2;if(verify&&!batch.empty())dst=readSidecar(src); /* each image of a folder checks against its own .sha256, never the first one's */
 static const wchar_t* operationNames[]={L"",L"Capture",L"Verify",L"Clone",L"Restore"};
 std::wstring summary=std::wstring(L"WayDisk ")+operationNames[mode()];
 if(reviewedClone){
  summary+=L"\r\nSource capacity: "+sizeLabel(reviewedClone->from.state.bytes);
  summary+=L"\r\nDestination capacity: "+sizeLabel(reviewedClone->to.state.bytes);
  if(!reviewedClone->ranges.empty())summary+=L"\r\nSelected partitions: "+std::to_wstring(reviewedClone->ranges.size());
 }
 report=batch.empty()||batchAt==0?summary:report+L"\r\n\r\n"+summary;
 if(namingMode()&&!prepareFolder(w,dst))return;
 if((hardwareMode()&&hardwareScan)||(erasing&&!reviewedClone)||(mode()==1&&(!reviewedSource||text(sourceBox)!=capture.device))){
  status(toneWarn,L"Review the disk again",L"The disk selection or inventory changed during confirmation.");return;
 }
#ifdef IMAGE_UI_START_TEST
 if(mode()==1&&scratchCapture(captureDisk))src=testCaptureSource;
#endif
 snapshotJobRow();if(!launchImageWorker(w,src,dst,verify,false,std::move(discard),std::move(capture))){if(batchAt==0)batch.clear();status(toneBad,L"The image worker could not start",L"No operation is running; try again.");return;}
 lastOutput=namingMode()?fullPath(dst):L"";jobImage=mode()==1?lastOutput:(mode()==2||mode()==4)?fullPath(src):L"";jobHasDisk=false;jobTarget=MAXDWORD;jobIdentity.clear();
 if(mode()==1){auto i=SendMessageW(diskCombo,CB_GETCURSEL,0,0);if(i>=0&&size_t(i)<hardwareDisks.size()){jobDisk=hardwareDisks[size_t(i)];jobHasDisk=true;jobIdentity=jobDisk.state.identity;}}else if(reviewedClone){jobIdentity=reviewedClone->to.state.identity;jobTarget=reviewedClone->to.state.number;}
 jobStarted(w);
}
static std::wstring nextReportName(const std::wstring& imagePath){
 static std::atomic<unsigned> sequence{0};
 return fs::path(imagePath).filename().wstring()+L".report-"+std::to_wstring(GetCurrentProcessId())+L"-"+
  std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++sequence)+L".txt";
}
static bool reportFolderMatches(const Handle& pinned,const std::wstring& imagePath){
 if(!pinned.valid())return false;
 Handle current;pinReportFolder(current,imagePath);
 BY_HANDLE_FILE_INFORMATION before{},now{};
 return current.valid()&&GetFileInformationByHandle(pinned.h,&before)&&GetFileInformationByHandle(current.h,&now)&&
  before.dwVolumeSerialNumber==now.dwVolumeSerialNumber&&before.nFileIndexHigh==now.nFileIndexHigh&&
  before.nFileIndexLow==now.nFileIndexLow;
}
#ifdef IMAGE_UI_START_TEST
static decltype(&WriteFile) reportWrite=WriteFile;
#else
static constexpr auto reportWrite=WriteFile;
#endif
static bool savePinnedReport(const Handle& folder,const std::wstring& imagePath,const std::wstring& leaf,const std::wstring& body){
 Handle staged;DWORD error=ERROR_PATH_NOT_FOUND;
 try{
  if(!reportFolderMatches(folder,imagePath)){SetLastError(error);return false;}
  openJournalSide(staged,folder.h,L".waymark-report");
  if(writeText(staged.h,utf8(body),reportWrite)&&FlushFileBuffers(staged.h)){
   if(reportFolderMatches(folder,imagePath)){
    publishJournalSide(staged.h,leaf,false);
    return true;
   }
  }else error=GetLastError();
 }catch(const Failure& failure){error=failure.code;}
 catch(const std::exception&){error=ERROR_GEN_FAILURE;}
 if(staged.valid()){
  FILE_DISPOSITION_INFO remove{TRUE};
  SetFileInformationByHandle(staged.h,FileDispositionInfo,&remove,sizeof(remove));staged.close();
 }
 SetLastError(error?error:ERROR_WRITE_FAULT);return false;
}
struct AutomaticReport {DWORD reportError=0;bool activitySaved=false;};
static AutomaticReport saveNextToImage(const Handle& folder,const std::wstring& headline,const Result& result,const std::wstring& captureOptions){
 SYSTEMTIME t{};GetLocalTime(&t);wchar_t stamp[32];
 swprintf_s(stamp,L"%04u-%02u-%02u %02u:%02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
 static const wchar_t* operations[]={L"",L"Capture",L"Verify",L"Clone",L"Restore"};
 // Image header descriptions, comments, paths and hardware identifiers may contain serials.
 std::wstring body=std::wstring(L"WayDisk ")+operations[mode()]+L" / "+stamp+L"\r\n"+headline+L"\r\n"+captureOptions;
 if(result.bytes)body+=L"Data processed: "+sizeLabel(result.bytes)+L"\r\n";
 if(result.error)body+=L"Windows error code: "+std::to_wstring(result.error)+L"\r\n";
 if(!result.sha256.empty())body+=L"SHA-256: "+result.sha256+L"\r\n";
 if(!result.bad.empty()){
  body+=L"Unreadable byte ranges written as zeros (start - end, exclusive):\r\n";
  for(const auto& range:result.bad)body+=std::to_wstring(range.first)+L" - "+std::to_wstring(range.second)+L"\r\n";
 }
 AutomaticReport saved;
 for(unsigned attempt=0;attempt<5;++attempt){
  if(savePinnedReport(folder,jobImage,nextReportName(jobImage),body)){saved.reportError=0;break;}
  saved.reportError=GetLastError();
  if(saved.reportError!=ERROR_FILE_EXISTS&&saved.reportError!=ERROR_ALREADY_EXISTS)break;
 }
 if(reportFolderMatches(folder,jobImage))saved.activitySaved=bench_log::append(fs::path(jobImage).parent_path().wstring(),
  {stamp,L"WayDisk "+std::wstring(operations[mode()]),report_privacy::redact(fs::path(jobImage).filename().wstring()),L"",
   result.bytes?sizeLabel(result.bytes):L"",result.sha256,headline});
 return saved;
}
// An existing file is never overwritten; a path that cannot be used is explained instead of ignored.
static bool saveReportTo(HWND w,const std::wstring&path){try{const auto full=fullPath(path);if(normalFilePath(full)&&atomic_text_save::save(full,report_privacy::redact(report),atomic_text_save::Mode::CreateOnly))return true;}catch(const std::exception&){} // written beside, then moved into place: a failed save leaves no partial report
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=w;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=dialogTitle;c.pszMainIcon=TD_WARNING_ICON;c.pszMainInstruction=L"The report was not saved";c.pszContent=L"Choose a new report filename in a writable folder. An existing file is never overwritten.";c.dwCommonButtons=TDCBF_OK_BUTTON;c.nDefaultButton=IDOK;ui::askConfig(c);return false;}
static void saveReport(HWND w){if(report.empty())return;wchar_t path[32768]=L"Waymark-image-report.txt";OPENFILENAMEW o{sizeof(o)};o.hwndOwner=w;o.lpstrFile=path;o.nMaxFile=32768;o.lpstrFilter=L"Text report\0*.txt\0\0";o.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;o.lpstrDefExt=L"txt";if(!GetSaveFileNameW(&o))return;
 saveReportTo(w,path);
}
// Disk layout overview (Macrium style): a disk header line, then one box per partition with its
// number, label, drive letter, file system and used space; unallocated space and the space beyond the
// copied data get their own boxes. It only reflects the current choices; nothing is written before Start.
static const physical::Disk* pick(HWND combo){auto i=SendMessageW(combo,CB_GETCURSEL,0,0);return i>=0&&size_t(i)<hardwareDisks.size()?&hardwareDisks[size_t(i)]:nullptr;}
struct MapRow {std::wstring name,title,disk,detail;bool known=false,removable=false;uint64_t bytes=0;std::vector<physical::Part> parts;std::vector<std::pair<uint64_t,uint64_t>> replaced;bool unmatched=false;uint64_t tailStart=0;int tail=0; /* 0 none, 1 zeros, 2 old data kept, 3 old partitions removed */};
static void describeDisk(MapRow&row,const physical::Disk&d){row.known=true;row.bytes=d.state.bytes;row.parts=d.parts;row.removable=d.bus==L"USB"||d.bus==L"SD"||d.bus==L"MMC";row.disk=L"Disk "+(d.state.number==MAXDWORD?L"?":std::to_wstring(d.state.number));row.detail=physical::capacityLabel(d.state.bytes)+L"\n"+physical::wide(d.state.layout)+L"  "+d.bus;row.title=d.model;}
static std::vector<MapRow> mapRows(){
 const physical::Disk*target=pick(targetCombo);MapRow from,now,after;bool image=mode()==2||mode()==4;
 from.name=image?L"Image":L"Source";if(image){from.known=imageBytes>0;from.bytes=imageBytes;from.parts=imageParts;from.title=imageTitle;from.disk=L"Image";from.detail=sizeLabel(imageBytes)+L"\n"+fs::path(text(sourceBox)).extension().wstring();}else if(auto s=pick(diskCombo))describeDisk(from,*s);
 now.name=L"Now";if(target)describeDisk(now,*target);
 after.name=mode()==4?L"After restore":L"After clone";
 if(target&&from.known&&mode()==4&&inPlace()){
  after=now;after.name=L"After restore";const auto chosen=tickedParts();
  if(!chosen.empty())try{after.replaced=physical::inPlaceRanges(partRows,after.parts,chosen);}catch(const std::exception&){after.known=false;after.unmatched=true;}
 }else if(target&&from.known){after.known=true;after.bytes=target->state.bytes;after.title=now.title;after.disk=now.disk;after.detail=now.detail;after.removable=now.removable;for(auto p:from.parts)if(p.start<after.bytes){p.letter.clear();after.parts.push_back(p);}after.tailStart=std::min(from.bytes,after.bytes);after.tail=after.tailStart<after.bytes?(eraseLevel()==2?1:eraseLevel()==1?3:2):0;}
 return {from,now,after};}
// What the job view draws: the source (capture, verify) or the destination after the job (clone, restore).
static MapRow jobRow;
// Approximate image sizes use the existing Windows-file sample. Throughput depends
// on the selected disk and the codec, so all four numbers are estimates.
static std::wstring compressionCaption(int at,uint64_t data,ULONGLONG readRate){
 static const wchar_t*const labels[]={L"None",L"Low",L"Medium",L"High"};
 if(!data)return labels[at];
 const double share[]={1.0,0.55,0.47,0.37};
 const double codecRate[]={0,250e6,125e6,3.2e6*double(wimg::workers())};
 const double rate=readRate?double(readRate):100e6;
 const double minutes=double(data)/(at?std::min(rate,codecRate[at]):rate)/60;
 const auto time=minutes>=90?std::to_wstring(uint64_t(minutes/60+0.5))+L"h":
                            std::to_wstring(std::max(uint64_t(1),uint64_t(minutes+0.5)))+L"m";
 return std::wstring(labels[at])+L" \u00B7 "+image::sizeLabel(uint64_t(double(data)*share[at]))+L" \u00B7 "+time;
}
static void showLevel(){
 const auto* disk=mode()==1?pick(diskCombo):nullptr;
 uint64_t data=0;
 if(disk){
  if(captureFreeSpace(disk,SendMessageW(intelligentBox,BM_GETCHECK,0,0)==BST_CHECKED)&&!disk->parts.empty())
   for(const auto& part:disk->parts)data+=part.used?part.used:part.length;
  else data=disk->state.bytes;
 }
 const auto rate=disk&&!disk->state.identity.empty()&&disk->state.identity==measuredSpeed.identity?measuredSpeed.bytesPerSecond:0;
 for(int i=0;i<4;++i){
  if(i==selectedCompression)SetPropW(levelButtons[i],L"WaymarkSelected",(HANDLE)1);
  else RemovePropW(levelButtons[i],L"WaymarkSelected");
  const auto caption=compressionCaption(i,data,rate);
  if(text(levelButtons[i])!=caption)SetWindowTextW(levelButtons[i],caption.c_str());
  InvalidateRect(levelButtons[i],nullptr,FALSE);
 }
 const std::wstring note=(data?(rate?L"Estimates use Test speed. ":L"Estimates use a typical read speed. "):L"")+
                         std::wstring(L"High uses more CPU time to make a smaller image.");
 SetWindowTextW(levelNote,note.c_str());
}
static void completeJobRow(const Result& result){
 jobRow={};
 jobRow.name=result.incomplete?L"Observed destination (incomplete)":L"Observed destination";
 if(result.destinationLayout)describeDisk(jobRow,*result.destinationLayout);
 else jobRow.detail=result.incomplete?L"Destination is incomplete. Its layout could not be read.":L"The destination layout could not be read.";
}
static void snapshotJobRow(){auto rows=mapRows();jobRow=(mode()==3||mode()==4)&&rows[2].known?rows[2]:rows[0];}
// Hover text for every drawn box, so narrow partitions (EFI, MSR, recovery) can still be read in full.
struct HitBox {HWND owner;RECT r;std::wstring tip;};static std::vector<HitBox> hitBoxes;static HWND layoutTip;static int hoverBox=-1;
static LRESULT CALLBACK layoutHover(HWND h,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_MOUSEMOVE){POINT p{GET_X_LPARAM(b),GET_Y_LPARAM(b)};int found=-1;for(size_t i=0;i<hitBoxes.size();++i)if(hitBoxes[i].owner==h&&PtInRect(&hitBoxes[i].r,p))found=int(i);if(found!=hoverBox){hoverBox=found;SendMessageW(layoutTip,TTM_POP,0,0);SendMessageW(layoutTip,TTM_ACTIVATE,found>=0,0);}}
 if(m==WM_MOUSELEAVE)hoverBox=-1;if(m==WM_NCDESTROY)RemoveWindowSubclass(h,layoutHover,3);return DefSubclassProc(h,m,a,b);}
static void addLayoutTip(HWND w,HWND control){if(!layoutTip){layoutTip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,0,0,0,0,w,nullptr,nullptr,nullptr);SendMessageW(layoutTip,TTM_SETMAXTIPWIDTH,0,ui::d(320));}
 TTTOOLINFOW t{};t.cbSize=sizeof(t);t.uFlags=TTF_IDISHWND|TTF_SUBCLASS;t.hwnd=w;t.uId=UINT_PTR(control);t.lpszText=LPSTR_TEXTCALLBACKW;SendMessageW(layoutTip,TTM_ADDTOOLW,0,LPARAM(&t));SetWindowSubclass(control,layoutHover,3,0);}
// The disk drawings keep their soft tints in the normal theme and use system colours in High Contrast (ui:: has no token for these tints).
// Small icons of the image list at the current DPI; the previous list is destroyed, so call again after a DPI change.
static void loadImageIcons(){HIMAGELIST icons=ImageList_Create(ui::d(16),ui::d(16),ILC_COLOR32|ILC_MASK,2,0);SHSTOCKICONINFO folder{sizeof(folder)};if(SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER,SHGSI_ICON|SHGSI_SMALLICON,&folder))){ImageList_AddIcon(icons,folder.hIcon);DestroyIcon(folder.hIcon);}
 HICON image=ui::icon(107,16);if(!image){SHSTOCKICONINFO disk{sizeof(disk)};if(SUCCEEDED(SHGetStockIconInfo(SIID_DRIVEFIXED,SHGSI_ICON|SHGSI_SMALLICON,&disk)))image=disk.hIcon;}ImageList_AddIcon(icons,image);if(auto old=ListView_SetImageList(imagesList,icons,LVSIL_SMALL))ImageList_Destroy(old);}
static COLORREF kindColor(const std::wstring&k){if(ui::highContrast)return ui::accent;return k==L"EFI"?RGB(214,140,40):k==L"MSR"?RGB(140,150,160):k==L"Recovery"?RGB(40,140,120):k==L"Other"||k==L"Linux"?RGB(120,90,170):ui::accent;}
// Left: disk icon, "Disk 0" / "Image" and its size and type. Right: the model or image name, then one box per
// partition (coloured stripe by type, number - label (letter), type, used bar, used / size).
static void drawDisk(HWND owner,HDC dc,RECT r,const MapRow&row,bool compact,const wchar_t*empty,double progress=-1){
 auto fill=[&](RECT x,COLORREF c){HBRUSH b=CreateSolidBrush(c);FillRect(dc,&x,b);DeleteObject(b);};fill(r,ui::white);SetBkMode(dc,TRANSPARENT);auto oldFont=SelectObject(dc,ui::body);
 if(!row.known){if(!*empty){SelectObject(dc,oldFont);return;}RECT box=r;InflateRect(&box,0,-ui::d(2));ui::roundRect(dc,box,ui::d(8),ui::tintSoft(),ui::hairline());ui::glyph(dc,RECT{box.left+ui::d(14),box.top,box.left+ui::d(44),box.bottom},0xEDA2,ui::ruleStrong(),18);
  RECT t=box;t.left+=ui::d(52);SetTextColor(dc,ui::muted);DrawTextW(dc,empty,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);SelectObject(dc,oldFont);return;}
 const bool bare=row.disk.empty();const int panel=bare?0:ui::d(compact?104:118);RECT ir{r.left,r.top+ui::d(2),r.left+ui::d(30),r.top+ui::d(30)};if(!bare){
 if(ui::glyphFace())ui::glyph(dc,ir,row.name==L"Image"?wchar_t(0xE7B8):row.removable?wchar_t(0xE88E):wchar_t(0xEDA2),ui::accent,22); /* cached icon font, never one per paint */
 else{RECT box{ir.left,ir.top+ui::d(4),ir.left+ui::d(24),ir.top+ui::d(20)};ui::roundRect(dc,box,ui::d(3),ui::tintFill(),ui::accent);}
 RECT name{r.left+ui::d(32),r.top,r.left+panel,r.top+ui::d(20)};SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,row.disk.c_str(),-1,&name,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
 RECT detail{r.left+ui::d(32),name.bottom,r.left+panel-ui::d(6),r.bottom};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,row.detail.c_str(),-1,&detail,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX);
 }RECT head{r.left+panel,r.top,r.right,r.top+(row.title.empty()?0:ui::d(18))};DrawTextW(dc,row.title.c_str(),-1,&head,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 RECT area{head.left,head.bottom+(row.title.empty()?0:ui::d(4)),r.right,r.bottom};
 struct Seg{uint64_t start,length;const physical::Part*part;int kind;};std::vector<Seg> segs;auto parts=row.parts;std::sort(parts.begin(),parts.end(),[](const physical::Part&x,const physical::Part&y){return x.start<y.start;});
 const uint64_t limit=row.tail?row.tailStart:row.bytes,minimum=std::max<uint64_t>(16ull<<20,row.bytes/200);uint64_t pos=0;
 for(auto&p:parts){if(p.start>pos&&p.start-pos>=minimum)segs.push_back({pos,p.start-pos,nullptr,1});segs.push_back({p.start,p.length,&p,0});pos=std::max(pos,p.start+p.length);}
 if(limit>pos&&limit-pos>=minimum)segs.push_back({pos,limit-pos,nullptr,1});if(row.tail)segs.push_back({row.tailStart,row.bytes-row.tailStart,nullptr,1+row.tail});
 if(segs.empty())segs.push_back({0,row.bytes,nullptr,1});
 // Widths follow the sizes. A part too small to see keeps a minimum width and the others share the rest, so a 600 MB
 // EFI partition stays a sliver beside a 500 GB Windows partition instead of taking an equal tile.
 // Every part keeps room for its name and size; only when a disk has more parts than that allows do they shrink, and
 // then the narrow ones are named in a line under the bar.
 RECT strip=area;const int gap=ui::d(3),n=int(segs.size()),total=std::max(1,int(strip.right-strip.left)-gap*(n-1)),least=std::max(1,std::min<int>(ui::d(compact?82:100),total/std::max(n,1)));
 const bool legend=least<ui::d(44)&&area.bottom-area.top>=ui::d(60);if(legend)strip.bottom-=ui::d(22);
 std::vector<int> widths(size_t(n),least);std::vector<char> pinned(size_t(n),0);
 for(int round=0;round<n;++round){int free=total;uint64_t rest=0;for(int i=0;i<n;++i)if(pinned[size_t(i)])free-=least;else rest+=segs[size_t(i)].length;bool again=false;
  for(int i=0;i<n;++i)if(!pinned[size_t(i)]){widths[size_t(i)]=int(double(std::max(free,0))*double(segs[size_t(i)].length)/double(std::max<uint64_t>(rest,1)));if(widths[size_t(i)]<least){pinned[size_t(i)]=1;widths[size_t(i)]=least;again=true;}}
  if(!again)break;}
 struct Named {std::wstring text;COLORREF color;};std::vector<Named> names; // parts too narrow for their own label
 const auto mix=[](COLORREF c,double keep){return RGB(int(GetRValue(c)*keep+255*(1-keep)),int(GetGValue(c)*keep+255*(1-keep)),int(GetBValue(c)*keep+255*(1-keep)));};
 int x=strip.left;
 for(int i=0;i<n;++i){auto&g=segs[size_t(i)];const int width=i==n-1?int(strip.right)-x:widths[size_t(i)];RECT b{x,strip.top,x+width,strip.bottom};x+=width+gap;
  // One block per part: a light tint of its type colour, the used space filled from the left in a stronger shade.
  const COLORREF hue=g.part?kindColor(g.part->kind):ui::ruleStrong();COLORREF good,ignored;ui::tone(1,good,ignored);
  const COLORREF back=ui::highContrast?GetSysColor(COLOR_WINDOW):g.part?mix(hue,0.10):g.kind==2?good:ui::tintSoft();
  const bool replaced=g.part&&std::find(row.replaced.begin(),row.replaced.end(),std::make_pair(g.start,g.length))!=row.replaced.end();
  ui::roundRect(dc,b,ui::d(5),back,ui::highContrast?ui::ink:g.part?mix(hue,0.35):ui::hairline());
  if(replaced){RECT mark=b;InflateRect(&mark,-ui::d(3),-ui::d(3));mark.bottom=mark.top+ui::d(3);if(mark.right>mark.left)ui::roundRect(dc,mark,ui::d(1),ui::accent,CLR_NONE);}
  if(g.part&&g.part->used&&progress<0&&width>=ui::d(44)){RECT used=b;InflateRect(&used,-1,-1);used.right=used.left+LONG(double(used.right-used.left)*std::min(1.0,double(g.part->used)/double(std::max<uint64_t>(g.part->length,1))));
   if(used.right-used.left>=ui::d(4))ui::roundRect(dc,used,ui::d(4),ui::highContrast?GetSysColor(COLOR_BTNFACE):mix(hue,0.28),CLR_NONE);}
  if(progress>=0){const double reached=double(limit)*progress; /* bytes of this disk already copied */ if(double(g.start)<reached){COLORREF copied,unused;ui::tone(shown.state==1?1:shown.state==2?3:0,copied,unused);if(ui::highContrast)copied=GetSysColor(COLOR_BTNFACE);RECT done=b;InflateRect(&done,-1,-1);done.right=done.left+LONG(double(done.right-done.left)*std::min(1.0,(reached-double(g.start))/double(std::max<uint64_t>(g.length,1))));if(done.right-done.left>=ui::d(8))ui::roundRect(dc,done,ui::d(4),copied,CLR_NONE);}}
  std::wstring first,second,size;
  if(g.part){auto&p=*g.part;first=(p.number?std::to_wstring(p.number)+L" - ":L"")+(p.label.empty()?p.kind:p.label)+(p.letter.empty()?L"":L" ("+p.letter+L")");second=std::wstring(p.active?L"Active - ":L"")+(p.fs.empty()?p.kind:(p.kind==L"Data"||p.kind==L"NTFS"||p.kind==L"FAT32"||p.kind==L"FAT"?p.fs:p.kind+L" - "+p.fs));size=p.used?image::sizeLabel(p.used)+L" of "+image::sizeLabel(p.length)+L" used":image::sizeLabel(p.length);}
  else{first=g.kind==1||g.kind==3?L"Unallocated":g.kind==2?L"Zeros":L"Old partitions removed";size=image::sizeLabel(g.length);}
  hitBoxes.push_back({owner,b,first+(second.empty()?L"":L"\n"+second)+L"\n"+size+(replaced?L"\nWill be replaced":L"")});
  RECT t=b;InflateRect(&t,-ui::d(8),0);
  const auto fits=[&](const std::wstring& s,HFONT font){SelectObject(dc,font);SIZE z{};GetTextExtentPoint32W(dc,s.c_str(),int(s.size()),&z);return z.cx<=t.right-t.left;};
  if(g.part){auto&p=*g.part;if(!fits(first,ui::strong)){const std::wstring name=(p.label.empty()?p.kind:p.label)+(p.letter.empty()?L"":L" ("+p.letter+L")"),n=p.number?std::to_wstring(p.number)+L" ":L"";
   /* shorter forms keep the partition number as long as it fits, so a block reads "4 Recovery", never a bare "Recovery" */
   first.clear();for(const auto& candidate:{n+name,name==p.kind?std::wstring():n+p.kind,name,p.kind})if(!candidate.empty()&&fits(candidate,ui::strong)){first=candidate;break;}}}
  if(first.empty()||width<ui::d(44)){ // too narrow: a centred number, and its name under the bar
   const std::wstring tag=g.part&&g.part->number?std::to_wstring(g.part->number):L"";
   if(width>=ui::d(12)&&!tag.empty()){SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::ink);RECT c=b;DrawTextW(dc,tag.c_str(),-1,&c,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);}
   if(legend)names.push_back({(tag.empty()?L"":tag+L"  ")+(g.part?(g.part->label.empty()?g.part->kind:g.part->label):first)+L"  "+image::sizeLabel(g.length),g.part?hue:ui::ruleStrong()});
   continue;}
  const std::wstring detail=fits((second.empty()?L"":second+L"  ·  ")+size,ui::captionFont)?(second.empty()?L"":second+L"  ·  ")+size:fits(size,ui::captionFont)?size:fits(image::sizeLabel(g.length),ui::captionFont)?image::sizeLabel(g.length):L"";
  const int line=ui::d(18),lines=detail.empty()||b.bottom-b.top<line*2+ui::d(8)?1:2,top=b.top+((b.bottom-b.top)-line*lines)/2;
  if(lines==1){const std::wstring both=first+L"  ·  "+size;RECT one{t.left,top,t.right,top+line};SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,(fits(both,ui::strong)?both:first).c_str(),-1,&one,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);continue;}
  RECT l1{t.left,top,t.right,top+line};SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,first.c_str(),-1,&l1,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  RECT l2{t.left,l1.bottom,t.right,l1.bottom+line};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,detail.c_str(),-1,&l2,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);}
 if(legend&&!names.empty()){SelectObject(dc,ui::captionFont);int at=strip.left;const int mid=(strip.bottom+ui::d(4)+area.bottom)/2;
  for(size_t k=0;k<names.size();++k){auto& item=names[k];SIZE z{};GetTextExtentPoint32W(dc,item.text.c_str(),int(item.text.size()),&z);if(at+ui::d(12)+z.cx>strip.right){const std::wstring more=L"+"+std::to_wstring(names.size()-k)+L" more";RECT rest{at,mid-ui::d(9),strip.right,mid+ui::d(9)};SetTextColor(dc,ui::muted);DrawTextW(dc,more.c_str(),-1,&rest,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);break;}
   RECT swatch{at,mid-ui::d(4),at+ui::d(8),mid+ui::d(4)};ui::roundRect(dc,swatch,ui::d(2),ui::highContrast?ui::ink:item.color,CLR_NONE);
   RECT label{at+ui::d(12),mid-ui::d(9),at+ui::d(12)+z.cx,mid+ui::d(9)};SetTextColor(dc,ui::muted);DrawTextW(dc,item.text.c_str(),-1,&label,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);at=label.right+ui::d(14);}}
 SelectObject(dc,oldFont);}
// The disk pickers draw each disk as a small card: icon, "Disk N  model", size, layout, bus and letters, a
// proportional partition bar (list only) and a state pill, so the list itself shows what is on every disk.
struct DiskState {std::wstring label;int level;};
static DiskState diskState(const physical::Disk&d,bool target,bool live){const auto why=target?targetReason(d):live?physical::liveSourceUnavailable(d):physical::sourceUnavailable(d);if(why.empty())return {target?L"Can be overwritten":L"Ready",toneGood};
 if(target&&(d.state.running||!d.osKnown))return {L"Windows disk",toneBad};if(!d.rawReadable&&d.rawReadError==ERROR_ACCESS_DENIED)return {L"Needs administrator",toneWarn};if(target&&d.state.readOnly)return {L"Read-only",toneWarn};
if(!target&&!live&&!d.state.offline&&d.rawReadable)return {L"Tick Live clone",toneWarn};return {L"Unavailable",toneBad};}
static void drawDiskItem(DRAWITEMSTRUCT*p){HDC dc=p->hDC;RECT r=p->rcItem;const bool field=(p->itemState&ODS_COMBOBOXEDIT)!=0,selected=(p->itemState&ODS_SELECTED)&&!field;
 HBRUSH back=CreateSolidBrush(selected?ui::tintAccent():ui::white);FillRect(dc,&r,back);DeleteObject(back);SetBkMode(dc,TRANSPARENT);auto oldFont=SelectObject(dc,ui::body);const int pad=ui::d(12);
 const physical::Disk*d=p->itemID<hardwareDisks.size()?&hardwareDisks[p->itemID]:nullptr;
 if(!d){RECT t=r;t.left+=pad;SetTextColor(dc,ui::muted);DrawTextW(dc,p->CtlID==111?L"Choose the destination disk":L"Choose a disk",-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE);SelectObject(dc,oldFont);return;}
 const auto state=diskState(*d,p->CtlID==111,liveMode());
 const int lineTop=r.top+(field?(r.bottom-r.top-ui::d(36))/2:ui::d(6));RECT icon{r.left+pad,lineTop,r.left+pad+ui::d(28),lineTop+ui::d(36)};ui::glyph(dc,icon,d->bus==L"USB"||d->bus==L"SD"||d->bus==L"MMC"?0xE88E:0xEDA2,ui::accent,20);
 RECT pill{r.right-pad,lineTop,r.right-pad,lineTop+ui::d(36)};
 pill=ui::chip(dc,RECT{r.left,lineTop,r.right-pad,lineTop+ui::d(36)},state.label,state.level);
 std::wstring title=L"Disk "+(d->state.number==MAXDWORD?L"?":std::to_wstring(d->state.number))+L"   "+d->model,detail=physical::capacityLabel(d->state.bytes)+L"  \u00B7  "+physical::wide(d->state.layout)+L"  \u00B7  "+d->bus+(d->mounts.empty()?L"":L"  \u00B7  "+d->mounts)+(d->health.text.empty()?L"":L"  \u00B7  "+d->health.text);
 RECT l1{icon.right+ui::d(10),lineTop,pill.left-ui::d(12),lineTop+ui::d(19)},l2{l1.left,l1.bottom,l1.right,l1.bottom+ui::d(17)};
 SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,title.c_str(),-1,&l1,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,detail.c_str(),-1,&l2,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 if(!field&&d->state.bytes){RECT bar{l1.left,r.bottom-ui::d(12),r.right-pad,r.bottom-ui::d(7)};ui::roundRect(dc,bar,ui::d(2),ui::tintFill(),CLR_NONE);const double width=double(bar.right-bar.left);
  for(auto&part:d->parts){RECT s{bar.left+LONG(width*double(part.start)/double(d->state.bytes)),bar.top,bar.left+LONG(width*double(part.start+part.length)/double(d->state.bytes))-1,bar.bottom};s.right=std::min<LONG>(std::max<LONG>(s.right,s.left+ui::d(3)),bar.right);ui::roundRect(dc,s,ui::d(2),kindColor(part.kind),CLR_NONE);}}
 SelectObject(dc,oldFont);}
// A clone or restore stopped part-way leaves the destination disk unusable, so Cancel and closing ask first.
static bool confirmStop(HWND w){if(mode()!=3&&mode()!=4)return true;const bool restoring=mode()==4;TASKDIALOG_BUTTON buttons[]={{200,restoring?L"Stop the restore":L"Stop the clone"},{IDCANCEL,L"Keep running"}};
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=w;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=dialogTitle;c.pszMainIcon=TD_WARNING_ICON;
 c.pszMainInstruction=restoring?L"Stop the restore?":L"Stop the clone?";c.pszContent=L"The destination disk is left incomplete and will not start. Run the restore or clone again to finish it.";
 c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=IDCANCEL;return ui::askConfig(c)==200;}
// The running job, and afterwards its summary, on the shared progress card.
static progress_card::Card progressModel(){progress_card::Card c;const double f=shown.total?std::min(1.0,double(shown.done)/double(shown.total)):shown.state==1?1.0:0.0;
 c.permille=int(f*1000+0.0001);c.tone=shown.state==1?toneGood:shown.state==2?toneBad:toneInfo;
 c.title=shown.state==1?L"Finished":shown.state==2?L"Did not finish":shown.phase==5?L"Taking a VSS snapshot":shown.phase==physical::RestoreSourceVerificationPhase?L"Verifying source image":shown.phase==2?L"Reading back and verifying":L"Copying";
 c.detail=shown.state==0&&shown.phase==5?L"Volumes are locked briefly; copying starts next":shown.total?sizeLabel(shown.done)+L" of "+sizeLabel(shown.total):L"";
 const ULONGLONG rate=(shown.ms>=2000||(shown.state&&shown.ms))&&shown.done?shown.done*1000/shown.ms:0;const ULONGLONG readRate=shown.read&&shown.ms?shown.read*1000/shown.ms:0;
 const std::wstring speed=rate?std::to_wstring(rate/1000000)+L" MB/s":L"-"; /* effective: counts skipped free space, as Macrium does */
 if(rate&&readRate&&readRate*10<rate*9&&!(shown.state==0&&shown.phase==5))c.detail+=L" \u00b7 read "+std::to_wstring(readRate/1000000)+L" MB/s, free space skipped";
 c.figures={{shown.state?L"Average speed":L"Speed",speed},{shown.state?L"Data":L"Time left",shown.state?sizeLabel(shown.done):shown.state==0&&rate&&shown.total>shown.done?duration((shown.total-shown.done)/rate):L"-"},{L"Elapsed",duration(shown.ms/1000)}};return c;}
static void drawProgress(DRAWITEMSTRUCT*p){progress_card::draw(p->hDC,p->rcItem,progressModel(),ui::progressStyle());}
// Restore steps: Image, Destination, Confirm. Done steps carry a tick, the current one is filled.
static void drawStepper(DRAWITEMSTRUCT*p){HDC dc=p->hDC;RECT r=p->rcItem;HBRUSH g=CreateSolidBrush(ui::ground);FillRect(dc,&r,g);DeleteObject(g);SetBkMode(dc,TRANSPARENT);
 const wchar_t*names[]={L"Image",L"Destination",L"Confirm"};auto old=SelectObject(dc,ui::body);int width=0;
 for(int pass=0;pass<2;++pass){int x=pass?r.right-width:r.left;
  for(int i=0;i<3;++i){const bool done=i<restoreStep,on=i==restoreStep;RECT dot{x,(r.top+r.bottom)/2-ui::d(12),x+ui::d(24),(r.top+r.bottom)/2+ui::d(12)};SelectObject(dc,on?ui::strong:ui::body);SIZE s{};GetTextExtentPoint32W(dc,names[i],int(wcslen(names[i])),&s);RECT t{dot.right+ui::d(8),r.top,dot.right+ui::d(8)+s.cx,r.bottom};x=t.right+(i<2?ui::d(52):0);
   if(!pass)continue;ui::roundRect(dc,dot,ui::d(12),on||done?ui::accent:ui::white,on||done?ui::accent:ui::rule());
   if(done)ui::glyph(dc,dot,0xE73E,ui::white,12);else{wchar_t n[2]={wchar_t(L'1'+i),0};SetTextColor(dc,on?ui::white:ui::muted);DrawTextW(dc,n,1,&dot,DT_CENTER|DT_VCENTER|DT_SINGLELINE);SelectObject(dc,on?ui::strong:ui::body);}
   SetTextColor(dc,on||done?ui::ink:ui::muted);DrawTextW(dc,names[i],-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
   if(i<2){RECT line{t.right+ui::d(12),(r.top+r.bottom)/2,t.right+ui::d(40),(r.top+r.bottom)/2+ui::d(2)};HBRUSH l=CreateSolidBrush(done?ui::accent:ui::rule());FillRect(dc,&line,l);DeleteObject(l);}}
  width=x-r.left;}
 SelectObject(dc,old);}
static void drawBanner(DRAWITEMSTRUCT*p){ui::banner(p->hDC,p->rcItem,statusLevel,statusHeadline,ui::white,bannerBody?ui::d(44):0);}
// The read-only status text inside the banner takes the banner's tint.
// Height in DIPs that the status detail needs at a given width, so the Capture banner holds all of it without a scrollbar.
static int statusTextHeight(int width){const std::wstring body=text(statusBox);if(body.empty())return 0;HDC dc=GetDC(statusBox);const HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(statusBox,WM_GETFONT,0,0));RECT r{0,0,ui::d(std::max(40,width-8)),0};DrawTextW(dc,body.c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX);SelectObject(dc,old);ReleaseDC(statusBox,dc);return MulDiv(int(r.bottom),96,int(ui::dpi))+6;}
static LRESULT statusTint(HDC dc){static HBRUSH brush{};static COLORREF made=CLR_INVALID;COLORREF tint,strongColor;ui::tone(statusLevel,tint,strongColor);if(tint!=made){if(brush)DeleteObject(brush);brush=CreateSolidBrush(tint);made=tint;}SetBkColor(dc,tint);SetTextColor(dc,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):ui::ink);return LRESULT(brush);}
static bool compactLayout=false;
// 113: destination now + after; 119: the source disk or selected image.
static void drawMap(DRAWITEMSTRUCT*p){
 HDC dc=p->hDC;RECT all=p->rcItem;HBRUSH paper=CreateSolidBrush(ui::white);FillRect(dc,&all,paper);DeleteObject(paper);auto rows=mapRows();hitBoxes.erase(std::remove_if(hitBoxes.begin(),hitBoxes.end(),[&](const HitBox&x){return x.owner==p->hwndItem;}),hitBoxes.end());
 if(p->CtlID==119&&(job||resultShown)){drawDisk(p->hwndItem,dc,all,jobRow,compactLayout,resultShown?jobRow.detail.c_str():L"",shown.total?std::min(1.0,double(shown.done)/double(shown.total)):shown.state==1?1.0:0.0);return;}
 if(p->CtlID==119&&(mode()==1||mode()==3)){rows[0].disk.clear();rows[0].title.clear();}
 if(p->CtlID==119){drawDisk(p->hwndItem,dc,all,rows[0],compactLayout,mode()==2||mode()==4?L"Select an image in the list above to see its disk layout.":L"Choose a disk to see its layout.");return;}
 const int label=ui::d(104),gap=ui::d(10),h=(int(all.bottom-all.top)-gap)/2;
 for(int i=0;i<2;++i){auto&row=rows[size_t(i)+1];RECT l{all.left,all.top+i*(h+gap),all.left+label,all.top+i*(h+gap)+ui::d(20)};SetBkMode(dc,TRANSPARENT);auto old=SelectObject(dc,ui::strong);SetTextColor(dc,i?ui::accent:ui::ink);DrawTextW(dc,row.name.c_str(),-1,&l,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
  RECT why{l.left,l.bottom,l.right-ui::d(6),l.bottom+ui::d(34)};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,i?(mode()==4?(inPlace()?L"marked partitions replaced":L"what the image writes"):L"a copy of the source"):L"what is there today",-1,&why,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);
  if(i==1){ // the flow from today to the result: a line with an arrow head down the label column
   const int x=all.left+ui::d(8),from=all.top+ui::d(58),to=int(l.top)-ui::d(4);
   if(to-from>ui::d(12)){HPEN pen=CreatePen(PS_SOLID,(std::max)(1,ui::d(2)),ui::accent);auto was=SelectObject(dc,pen);MoveToEx(dc,x,from,nullptr);LineTo(dc,x,to-ui::d(6));SelectObject(dc,was);DeleteObject(pen);
    const POINT head[3]={{x-ui::d(5),to-ui::d(8)},{x+ui::d(5),to-ui::d(8)},{x,to}};HBRUSH b=CreateSolidBrush(ui::accent);auto pb=SelectObject(dc,b);auto pp=SelectObject(dc,GetStockObject(NULL_PEN));Polygon(dc,head,3);SelectObject(dc,pb);SelectObject(dc,pp);DeleteObject(b);}}
  RECT d{all.left+label,all.top+i*(h+gap),all.right,all.top+i*(h+gap)+h};drawDisk(p->hwndItem,dc,d,row,compactLayout,i?(row.unmatched?L"A ticked partition does not match the destination.":L"Choose a destination disk to preview the result."):L"Choose a destination disk.");}}
// ---- Existing images: folder-grouped list of .wimg files (header and trailer only; nothing is decoded). ----
struct ImageEntry {std::wstring path,folder,name;wimg::Summary info;};
static std::vector<ImageEntry> imageEntries;
static const wchar_t*imageFoldersKey=L"Software\\Waymark\\DiskImage";
static std::wstring imageState(const wchar_t* name){
 const auto local=waymark_local::folder();if(local.empty())return {};
 const auto destination=fs::path(local)/name;
 wchar_t root[32768]{};
 const DWORD used=GetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root,_countof(root));
 if(used&&used<_countof(root)&&GetFileAttributesW(destination.c_str())==INVALID_FILE_ATTRIBUTES){
  const auto legacy=fs::path(root).parent_path();
  const auto source=legacy/name;
  const DWORD attrs=GetFileAttributesW(source.c_str());
  if(_wcsicmp(legacy.filename().c_str(),L"Waymark-Data")==0&&bench_log::plainFolder(legacy.wstring())&&
     attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
   CopyFileW(source.c_str(),destination.c_str(),TRUE);
  }
 }
 return destination.wstring();
}
static std::wstring portableSettings(){
 return waymark_local::settingsFile();
}
static fs::path legacyDiskSettings(){
 const auto data=network_catalog::portableData();
 const auto owner=data.empty()?fs::path{}:data/L"settings.ini";
 if(portable_settings::legacyFile(owner))return owner;
 const auto runtime=network_catalog::environment(L"WAYMARK_RUNTIME_ROOT");
 const auto parent=runtime.parent_path();
 const auto legacy=parent/L"settings.ini";
 return runtime.is_absolute()&&_wcsicmp(parent.filename().c_str(),L"Waymark-Data")==0&&
        portable_settings::legacyFile(legacy)?legacy:fs::path{};
}
static constexpr wchar_t diskSettingsSection[]=L"DiskImage";
static bool migrationWarningPosted=false;
static void warnSettings(bool migration){
 if(migration&&migrationWarningPosted)return;
 if(const auto w=GetParent(imagesList);w&&PostMessageW(w,WM_APP+9,migration,0)&&migration)
  migrationWarningPosted=true;
}
// Image folders live in %LOCALAPPDATA%\Waymark\settings.ini ([DiskImage], paths joined by |, which never occurs in a Windows path).
// A value not there yet is taken once from the older places: Waymark-Data\settings.ini next to a portable Waymark (0.9.7),
// or HKCU\Software\Waymark\DiskImage (an installed Waymark until 0.9.8), which is deleted once the file holds the copy.
static std::optional<std::wstring> registryFolders(const wchar_t*value){
 HKEY k{};if(RegOpenKeyExW(HKEY_CURRENT_USER,imageFoldersKey,0,KEY_READ,&k)!=ERROR_SUCCESS)return {};
 std::optional<std::wstring> out;DWORD type=0,bytes=0;
 if(RegQueryValueExW(k,value,nullptr,&type,nullptr,&bytes)==ERROR_SUCCESS&&type==REG_MULTI_SZ){
  std::wstring data(bytes/sizeof(wchar_t)+2,L'\0');
  if(RegQueryValueExW(k,value,nullptr,nullptr,reinterpret_cast<BYTE*>(data.data()),&bytes)==ERROR_SUCCESS){
   out.emplace();for(auto p=data.c_str();*p;p+=wcslen(p)+1)*out+=(out->empty()?L"":L"|")+std::wstring(p);
  }
 }
 RegCloseKey(k);return out;
}
static std::vector<std::wstring> savedFolders(const wchar_t*value=L"Folders"){std::vector<std::wstring> out;
 portable_settings::Lock lock;
 const auto ini=portableSettings();
 auto data=portable_settings::read(ini,diskSettingsSection,value);
 if(!data){
  data=portable_settings::read(legacyDiskSettings(),diskSettingsSection,value);
  const bool fromRegistry=!data&&(data=registryFolders(value)).has_value();
  if(data){
   const bool copied=!lock.error&&portable_settings::write(ini,diskSettingsSection,value,data->c_str())&&portable_settings::read(ini,diskSettingsSection,value)==data;
   if(!copied)warnSettings(true);
   else if(fromRegistry)legacy_registry::forget(imageFoldersKey,value);
  }
 }
 if(data)for(size_t at=0;at<data->size();){
  auto end=data->find(L'|',at);if(end==std::wstring::npos)end=data->size();
  if(end>at)out.push_back(data->substr(at,end-at));at=end+1;
 }
 return out;
}
static void saveFolders(const std::vector<std::wstring>&list,const wchar_t*value=L"Folders"){
 portable_settings::Lock lock;
 std::wstring joined;for(auto&f:list)joined+=(joined.empty()?L"":L"|")+f;
 if(lock.error||!portable_settings::write(portableSettings(),diskSettingsSection,value,joined.c_str()))warnSettings(false);
}
static bool hasFolder(const std::vector<std::wstring>&list,const std::wstring&f){for(auto&o:list)if(!_wcsicmp(o.c_str(),f.c_str()))return true;return false;}
static void dropFolder(std::vector<std::wstring>&list,const std::wstring&f){list.erase(std::remove_if(list.begin(),list.end(),[&](const std::wstring&o){return !_wcsicmp(o.c_str(),f.c_str());}),list.end());}
static std::vector<std::wstring> imageFolders(){auto list=savedFolders();list.insert(list.begin(),namingFolder);std::vector<std::wstring> out;for(auto&f:list)if(!f.empty()&&!hasFolder(out,f))out.push_back(f);return out;}
// Added folders and their direct subfolders; "Hidden" holds what Remove took off (found subfolders and the default folder included).
struct ImageFind {HANDLE h;~ImageFind(){if(h!=INVALID_HANDLE_VALUE)FindClose(h);}};
static std::vector<std::wstring> imageDirs(const std::vector<std::wstring>&folders,const std::vector<std::wstring>&hidden){std::vector<std::wstring> dirs;auto addDir=[&](const std::wstring&d){if(!hasFolder(dirs,d)&&!hasFolder(hidden,d))dirs.push_back(d);};WIN32_FIND_DATAW f{};
 for(auto&folder:folders){DWORD at=GetFileAttributesW(folder.c_str());if(at==INVALID_FILE_ATTRIBUTES||!(at&FILE_ATTRIBUTE_DIRECTORY)||hasFolder(hidden,folder))continue;addDir(folder);HANDLE s=FindFirstFileW((folder+L"\\*").c_str(),&f);if(s==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();if(e!=ERROR_FILE_NOT_FOUND&&e!=ERROR_PATH_NOT_FOUND)throw Failure("Cannot enumerate an image folder.",e);continue;}ImageFind find{s};
  do{if((f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&wcscmp(f.cFileName,L".")&&wcscmp(f.cFileName,L".."))addDir(folder+L"\\"+f.cFileName);}while(FindNextFileW(s,&f));if(GetLastError()!=ERROR_NO_MORE_FILES)throw Failure("Image folder discovery did not finish.",GetLastError());}
 return dirs;}
// The catalogue shares the same local root in installed and portable editions.
static std::wstring catalogueFile(){if(!catalogue::testFile().empty())return catalogue::testFile();return imageState(L"image-catalogue.bin");}
static std::vector<ImageEntry> scanImages(const std::vector<std::wstring>&folders,const std::vector<std::wstring>&hidden,const std::wstring&file){std::vector<ImageEntry> entries;WIN32_FIND_DATAW f{};static bool loaded=false;if(!loaded&&!file.empty()){catalogue::load(file);loaded=true;}
 for(auto&dir:imageDirs(folders,hidden)){HANDLE s=FindFirstFileW((dir+L"\\*.wimg").c_str(),&f);if(s==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();if(e!=ERROR_FILE_NOT_FOUND&&e!=ERROR_PATH_NOT_FOUND)throw Failure("Cannot enumerate images.",e);continue;}ImageFind find{s};
  do{if(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)continue;ImageEntry e;e.folder=dir;e.name=f.cFileName;e.path=dir+L"\\"+f.cFileName;if(!hasFolder(hidden,e.path)&&catalogue::summary(e.path,(uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow,(uint64_t(f.ftLastWriteTime.dwHighDateTime)<<32)|f.ftLastWriteTime.dwLowDateTime,e.info))entries.push_back(std::move(e));}while(FindNextFileW(s,&f));if(GetLastError()!=ERROR_NO_MORE_FILES)throw Failure("Image discovery did not finish.",GetLastError());}
 std::stable_sort(entries.begin(),entries.end(),[](const ImageEntry&x,const ImageEntry&y){int c=_wcsicmp(x.folder.c_str(),y.folder.c_str());return c?c<0:x.info.header.created>y.info.header.created;});if(!file.empty())catalogue::save(file);return entries;}
// Macrium-style tree in a list: a bold folder row (folder icon, chevron, image count) and, when it is
// expanded, its images indented below it. lParam >= 0 is an image index, < 0 is -(folder index + 1).
static LPARAM imageRowParam(int row){LVITEMW it{};it.mask=LVIF_PARAM;it.iItem=row;return row>=0&&ListView_GetItem(imagesList,&it)?it.lParam:LPARAM(INT_MIN);}
static std::vector<std::wstring> imageFolderRows,collapsedFolders;static std::vector<size_t> imageFolderCounts;
static bool collapsed(const std::wstring&f){for(auto&c:collapsedFolders)if(!_wcsicmp(c.c_str(),f.c_str()))return true;return false;}
static void toggleFolder(const std::wstring&f){for(auto i=collapsedFolders.begin();i!=collapsedFolders.end();++i)if(!_wcsicmp(i->c_str(),f.c_str())){collapsedFolders.erase(i);return;}collapsedFolders.push_back(f);}
static std::wstring leafName(const std::wstring&f){auto leaf=fs::path(f).filename().wstring();return leaf.empty()?f:leaf;}
static bool visible(const ImageEntry&e); // the search filter
static void fillImagesList(bool fit=true){SendMessageW(imagesList,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(imagesList);imageFolderRows.clear();imageFolderCounts.clear();int row=0,selected=-1;
 auto add=[&](const std::wstring&name,int icon,int indent,LPARAM param,std::initializer_list<std::wstring> cols){LVITEMW it{};it.mask=LVIF_TEXT|LVIF_PARAM|LVIF_IMAGE|LVIF_INDENT;it.iItem=row++;it.iImage=icon;it.iIndent=indent;it.lParam=param;it.pszText=const_cast<wchar_t*>(name.c_str());int at=ListView_InsertItem(imagesList,&it);int c=1;for(auto&v:cols)ListView_SetItemText(imagesList,at,c++,const_cast<wchar_t*>(v.c_str()));return at;};
 for(size_t i=0;i<imageEntries.size();){auto&folder=imageEntries[i].folder;size_t end=i,matched=0;while(end<imageEntries.size()&&imageEntries[end].folder==folder)matched+=visible(imageEntries[end++]);if(!matched){i=end;continue;}int f=int(imageFolderRows.size());imageFolderRows.push_back(folder);imageFolderCounts.push_back(matched);bool open=!collapsed(folder);
  add(std::wstring(open?L"\u25BE  ":L"\u25B8  ")+leafName(folder),0,0,-(f+1),{});
  for(size_t k=i;open&&k<end;++k){auto&e=imageEntries[k];if(!visible(e))continue;int at=add(e.name,1,1,LPARAM(k),{capturedAt(e.info.header.created),sizeLabel(e.info.header.diskBytes),sizeLabel(e.info.fileBytes),std::wstring(e.info.header.comment,wcsnlen(e.info.header.comment,256))});if(!_wcsicmp(e.path.c_str(),text(sourceBox).c_str()))selected=at;}
  i=end;}
 if(!imageFilter.empty()&&!row)add(L"No images match \u201C"+imageFilter+L"\u201D",I_IMAGENONE,0,LPARAM(INT_MIN),{});
 if(selected>=0){ListView_SetItemState(imagesList,selected,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(imagesList,selected,FALSE);}
 SendMessageW(imagesList,WM_SETREDRAW,TRUE,0);InvalidateRect(imagesList,nullptr,TRUE);if(fit)ui::fitColumns(imagesList);if(IsWindowVisible(imagesList))imageLayout(GetParent(imagesList)); /* the list height follows its rows when the page scrolls */ // not while typing in the search box: the columns would jump
 if(!imageFilter.empty()&&!job){const auto src=text(sourceBox);for(auto&e:imageEntries)if(!_wcsicmp(e.path.c_str(),src.c_str())){if(!visible(e))SetWindowTextW(sourceBox,L"");break;}} // Restore and Verify must never act on an image the search hides; Browse and dropped files are not in the catalogue and stay
 if(imageEntries.empty()&&!job&&!resultShown){std::wstring where;for(auto&f:imageFolders())where+=L"\r\n  "+f;status(toneInfo,L"No Waymark images found yet",L"Looked in:"+where+L"\r\n\r\nUse Add folder to list another folder, Other image to open an image file, or drop a .wimg onto this window.");}}
static bool visible(const ImageEntry&e){return catalogue::matches(e.name+L" "+std::wstring(e.info.header.comment,wcsnlen(e.info.header.comment,256))+L" "+std::wstring(e.info.header.source,wcsnlen(e.info.header.source,1024))+L" "+capturedAt(e.info.header.created),imageFilter);}
static std::wstring imageDetails(const ImageEntry&e){
 std::wstring sha;
 for(auto b:e.info.trailer.sha256){wchar_t h[3];swprintf_s(h,L"%02x",b);sha+=h;}
 return report_privacy::redact(e.name+L"\r\nCaptured: "+capturedAt(e.info.header.created)+
   L"\r\nDisk size: "+sizeLabel(e.info.header.diskBytes)+L"\r\n"+hashName(e.info.header.version)+L": "+sha);
}
static bool copyText(HWND w,const std::wstring&t,decltype(&GlobalLock) lock=GlobalLock){
 const auto bytes=(t.size()+1)*sizeof(wchar_t);HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!data)return false;
 void* ptr=lock(data);if(!ptr){GlobalFree(data);return false;}memcpy(ptr,t.c_str(),bytes);GlobalUnlock(data);
 bool copied=false;if(OpenClipboard(w)){copied=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,data)!=nullptr;CloseClipboard();}
 if(!copied)GlobalFree(data);return copied;
}
static std::vector<std::wstring> folderSelection(){std::vector<std::wstring> out;auto p=imageRowParam(ListView_GetNextItem(imagesList,-1,LVNI_SELECTED));if(p==LPARAM(INT_MIN)||p>=0||size_t(-p-1)>=imageFolderRows.size())return out;for(auto&e:imageEntries)if(e.folder==imageFolderRows[size_t(-p-1)])out.push_back(e.path);return out;}
static void pickNewest(){const ImageEntry*best=nullptr;for(auto&e:imageEntries)if(!best||e.info.header.created>best->info.header.created)best=&e;if(best){SetWindowTextW(sourceBox,best->path.c_str());fillImagesList();}}
static void toggleFolderRow(int row){auto p=imageRowParam(row);if(p<0&&p!=LPARAM(INT_MIN)&&size_t(-p-1)<imageFolderRows.size()){toggleFolder(imageFolderRows[size_t(-p-1)]);fillImagesList();}}
static LRESULT imagesNotify(NMHDR*n){
 if(n->code==LVN_GETINFOTIPW){auto tip=reinterpret_cast<NMLVGETINFOTIPW*>(n);const auto p=imageRowParam(tip->iItem);if(p<0&&p!=LPARAM(INT_MIN)&&size_t(-p-1)<imageFolderRows.size()&&tip->pszText&&tip->cchTextMax>0)wcsncpy_s(tip->pszText,tip->cchTextMax,imageFolderRows[size_t(-p-1)].c_str(),_TRUNCATE);return 0;}
 if(n->code==LVN_ITEMCHANGED){auto v=reinterpret_cast<NMLISTVIEW*>(n);if((v->uNewState&LVIS_SELECTED)&&!(v->uOldState&LVIS_SELECTED)&&v->lParam>=0&&size_t(v->lParam)<imageEntries.size())SetWindowTextW(sourceBox,imageEntries[size_t(v->lParam)].path.c_str());
  if((v->uNewState&LVIS_SELECTED)&&mode()==2){auto folder=folderSelection();SetWindowTextW(GetDlgItem(GetParent(imagesList),105),folder.empty()?L"Verify image":(L"Verify all "+std::to_wstring(folder.size())+L" images").c_str());EnableWindow(GetDlgItem(GetParent(imagesList),105),!folder.empty()||!text(sourceBox).empty());}return 0;}
 if(n->code==NM_CLICK||n->code==NM_DBLCLK){int row=reinterpret_cast<NMITEMACTIVATE*>(n)->iItem;if(n->code==NM_DBLCLK&&mode()==4&&imageRowParam(row)>=0){setRestoreStep(GetParent(imagesList),1);return 0;}toggleFolderRow(row);return 0;}
 if(n->code==LVN_KEYDOWN){auto k=reinterpret_cast<NMLVKEYDOWN*>(n)->wVKey;const int row=ListView_GetNextItem(imagesList,-1,LVNI_FOCUSED);const auto p=imageRowParam(row);
  if(k==VK_RETURN||k==VK_SPACE||((k==VK_LEFT||k==VK_RIGHT)&&p<0&&p!=LPARAM(INT_MIN)&&size_t(-p-1)<imageFolderRows.size()&&collapsed(imageFolderRows[size_t(-p-1)])==(k==VK_RIGHT)))toggleFolderRow(row);return 0;}
 if(n->code==NM_CUSTOMDRAW){auto c=reinterpret_cast<NMLVCUSTOMDRAW*>(n);const LPARAM p=LPARAM(c->nmcd.lItemlParam);if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
  if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT){if(p<0){SelectObject(c->nmcd.hdc,ui::strong);c->clrText=ui::ink;return CDRF_NEWFONT|CDRF_NOTIFYPOSTPAINT;}return CDRF_NOTIFYPOSTPAINT;}
  if(c->nmcd.dwDrawStage==CDDS_ITEMPOSTPAINT){RECT icon{};if(!ListView_GetItemRect(imagesList,int(c->nmcd.dwItemSpec),&icon,LVIR_ICON))return CDRF_DODEFAULT;RECT row{};ListView_GetItemRect(imagesList,int(c->nmcd.dwItemSpec),&row,LVIR_BOUNDS);
   HPEN pen=CreatePen(PS_SOLID,1,ui::ruleStrong());auto old=SelectObject(c->nmcd.hdc,pen);const int mid=(row.top+row.bottom)/2;
   if(p<0){size_t f=size_t(-p-1);bool children=f<imageFolderRows.size()&&!collapsed(imageFolderRows[f]);if(children){int x=(icon.left+icon.right)/2;MoveToEx(c->nmcd.hdc,x,icon.bottom,nullptr);LineTo(c->nmcd.hdc,x,row.bottom);}
    if(f<imageFolderRows.size()){RECT label{};ListView_GetItemRect(imagesList,int(c->nmcd.dwItemSpec),&label,LVIR_LABEL);wchar_t name[MAX_PATH]{};ListView_GetItemText(imagesList,int(c->nmcd.dwItemSpec),0,name,MAX_PATH);auto oldFont=SelectObject(c->nmcd.hdc,ui::strong);SIZE s{};GetTextExtentPoint32W(c->nmcd.hdc,name,int(wcslen(name)),&s);
     const size_t count=imageFolderCounts[f];const auto parent=fs::path(imageFolderRows[f]).parent_path().wstring();std::wstring more=std::to_wstring(count)+(count==1?L" image":L" images")+(parent.empty()?L"":L"   \u00B7   in "+parent);RECT t{label.left+s.cx+ui::d(22),row.top,row.right-ui::d(8),row.bottom};SelectObject(c->nmcd.hdc,ui::captionFont);SetBkMode(c->nmcd.hdc,TRANSPARENT);SetTextColor(c->nmcd.hdc,ui::muted);DrawTextW(c->nmcd.hdc,more.c_str(),-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_PATH_ELLIPSIS|DT_NOPREFIX);SelectObject(c->nmcd.hdc,oldFont);}}
   else if(size_t(p)<imageEntries.size()){size_t k=size_t(p);const LPARAM next=imageRowParam(int(c->nmcd.dwItemSpec)+1);const bool last=next<0||size_t(next)>=imageEntries.size()||imageEntries[size_t(next)].folder!=imageEntries[k].folder;int x=icon.left-(icon.right-icon.left)/2;
    MoveToEx(c->nmcd.hdc,x,row.top,nullptr);LineTo(c->nmcd.hdc,x,last?mid:row.bottom);MoveToEx(c->nmcd.hdc,x,mid,nullptr);LineTo(c->nmcd.hdc,icon.left-ui::d(2),mid);}
   SelectObject(c->nmcd.hdc,old);DeleteObject(pen);}
  return CDRF_DODEFAULT;}
 return 0;}
struct ImageScan {std::thread worker;std::atomic<bool>done{false};std::vector<ImageEntry> entries;bool failed=false;};
static std::unique_ptr<ImageScan> imageScan;static bool imageScanAgain=false,imageScanClose=false;
static void refreshImages(){if(imageScan){imageScanAgain=true;return;}auto folders=imageFolders(),hidden=savedFolders(L"Hidden");auto file=catalogueFile();auto pending=std::make_unique<ImageScan>();auto state=pending.get();
 try{state->worker=std::thread([state,folders=std::move(folders),hidden=std::move(hidden),file=std::move(file)]{try{state->entries=scanImages(folders,hidden,file);}catch(...){state->failed=true;}state->done=true;});}catch(...){status(toneWarn,L"The image scan could not start",L"Existing images remain listed. Try Refresh again.");return;}
 imageScan=std::move(pending);SetTimer(GetParent(imagesList),3,80,nullptr);if(!job&&!resultShown)status(toneInfo,L"Reading image folders...",L"Existing images remain available while the archive is checked.");}
static void finishImageScan(HWND w){if(!imageScan||!imageScan->done)return;imageScan->worker.join();auto completed=std::move(imageScan);KillTimer(w,3);if(imageScanClose){imageScanAgain=false;SendMessageW(w,WM_CLOSE,0,0);return;}if(imageScanAgain){imageScanAgain=false;refreshImages();return;}
 if(completed->failed){if(!job)status(toneWarn,L"The image scan did not finish",L"Existing images remain listed. Try Refresh again.");return;}imageEntries=std::move(completed->entries);fillImagesList();if((mode()==2||mode()==4)&&text(sourceBox).empty()&&!job)pickNewest();if(!job&&!resultShown&&!imageEntries.empty()&&(mode()==2||mode()==4))status(toneInfo,L"Image folders refreshed",std::to_wstring(imageEntries.size())+L" images found.");}
static bool pickFolder(HWND w,std::wstring&out){IFileOpenDialog*dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return false;DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);dialog->SetTitle(L"Add a folder that holds Waymark images");bool ok=false;
 if(SUCCEEDED(dialog->Show(w))){IShellItem*item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){out=path;CoTaskMemFree(path);ok=true;}item->Release();}}dialog->Release();return ok;}
// A drop opens a Waymark image, or a raw image whose size is whole 512-byte sectors; anything else is refused.
static bool droppable(const std::wstring&path){WIN32_FILE_ATTRIBUTE_DATA a{};if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a)||(a.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return false;auto ext=fs::path(path).extension().wstring();for(auto&c:ext)c=wchar_t(towlower(c));
 const uint64_t size=(uint64_t(a.nFileSizeHigh)<<32)|a.nFileSizeLow;return ext==L".wimg"||((ext==L".img"||ext==L".raw"||ext==L".dd"||ext==L".bin")&&size&&size%512==0);}
static void addImageFolder(const std::wstring&folder){auto hidden=savedFolders(L"Hidden");const auto before=hidden.size();dropFolder(hidden,folder);hidden.erase(std::remove_if(hidden.begin(),hidden.end(),[&](const std::wstring&h){return !_wcsicmp(fs::path(h).parent_path().wstring().c_str(),folder.c_str());}),hidden.end());if(hidden.size()!=before)saveFolders(hidden,L"Hidden");auto list=savedFolders();if(hasFolder(list,folder))return;list.push_back(folder);saveFolders(list);}
// A card arrived or left: the lists refresh; a newly arrived card is selected in Capture (or as the restore
// destination). Nothing starts by itself.
static void devicesChanged(HWND w){if(!job&&!resultShown&&hardwareMode())listOffline(w,true);}
static void finishHardwareScan(HWND w){
 if(!hardwareScan||!hardwareScan->done)return;
 hardwareScan->worker.join();auto completed=std::move(hardwareScan);KillTimer(w,4);
 if(hardwareClosing){SendMessageW(w,WM_CLOSE,0,0);return;}
 const bool again=std::exchange(hardwareAgain,false),hotplug=std::exchange(hardwareHotplug,false);
 if(again&&hardwareMode()){listOffline(w,hotplug||completed->hotplug);return;}
 if(completed->mode!=mode()||job||resultShown)return;
 if(!completed->error.empty()){applyHardware(w,{});status(toneBad,L"Could not read the disk list",completed->error);return;}
 std::vector<std::wstring> known;if(completed->hotplug)for(auto&d:hardwareDisks)known.push_back(d.path);
 applyHardware(w,std::move(completed->disks));if(known.empty()||(mode()==4&&restoreStep==0))return;
 for(size_t i=0;i<hardwareDisks.size();++i){const auto d=hardwareDisks[i];if(hasFolder(known,d.path)||!(d.bus==L"USB"||d.bus==L"SD"||d.bus==L"MMC")||mode()==3)continue;SendMessageW(mode()==1?diskCombo:targetCombo,CB_SETCURSEL,i,0);showHardwareSelection(w);
  status(statusLevel,L"New card: Disk "+std::to_wstring(d.state.number)+L", "+physical::capacityLabel(d.state.bytes)+L" "+d.bus+L".  "+statusHeadline,text(statusBox));return;}}
// Takes a folder off the list only; image files are never deleted. Add folder brings it back.
// Hidden also holds single image paths: Remove on an image row hides only that image.
static void removeImage(const std::wstring&path){auto hidden=savedFolders(L"Hidden");if(!hasFolder(hidden,path)){hidden.push_back(path);saveFolders(hidden,L"Hidden");}}
static void removeImageFolder(const std::wstring&folder){auto list=savedFolders();dropFolder(list,folder);saveFolders(list);auto hidden=savedFolders(L"Hidden");if(!hasFolder(hidden,folder)){hidden.push_back(folder);saveFolders(hidden,L"Hidden");}}
// Navigation rail on the left; on the right a heading and white cards on the light ground, with the
// actions along the bottom. Disk overviews use full boxes when there is room and compact ones otherwise.
// The image's partitions, ticked by default, for "Restore only the ticked partitions".
static void fillParts(const std::vector<physical::Part>& fresh,bool tick){partRows=fresh;ListView_DeleteAllItems(partsList);
 for(size_t i=0;i<partRows.size();++i){auto&p=partRows[i];std::wstring name=std::to_wstring(i+1)+L"  "+p.kind+(p.label.empty()?L"":L"  "+p.label),size=sizeLabel(p.length),start=L"at "+sizeLabel(p.start);
  LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=int(i);item.pszText=name.data();const int row=ListView_InsertItem(partsList,&item);ListView_SetItemText(partsList,row,1,size.data());ListView_SetItemText(partsList,row,2,start.data());ListView_SetCheckState(partsList,row,tick);}}
static void setRestoreStep(HWND w,int step){imageStop(w);imageScroll=0;restoreStep=step;const bool picking=step==0;resetReview(w);SendMessageW(verifyRestoreBox,BM_SETCHECK,BST_UNCHECKED,0);
 if(!picking){imageLayoutPath.clear();const auto path=text(sourceBox);loadImageLayout(path);
  std::vector<physical::Part> parts;
  try{auto file=std::make_shared<Handle>(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
   if(file->valid()){const auto* target=pick(targetCombo);auto image=physical::imageEndpoint(file,path,target?target->state.logical:512);const auto state=image.state();
    parts=physical::layoutParts(image.read,state.logical,state.bytes);
    for(auto&part:parts)for(const auto&meta:imageParts)if(part.start==meta.start&&part.length==meta.length){part.label=meta.label;break;}
   }
  }catch(const std::exception&){}
  fillParts(parts,true);
 }else{SendMessageW(partsBox,BM_SETCHECK,BST_UNCHECKED,0);EnableWindow(eraseBox,TRUE);EnableWindow(growBox,TRUE);}
 SetWindowTextW(subtitle,picking?L"Choose the image to restore. Nothing is written until you confirm.":L"Choose the destination disk and check the preview. Nothing is written until you confirm.");
 SetWindowTextW(GetDlgItem(w,105),restoreAction());
 if(picking)RemovePropW(GetDlgItem(w,105),L"WaymarkDanger");else SetPropW(GetDlgItem(w,105),L"WaymarkDanger",(HANDLE)1);
 if(picking)fillImagesList();showHardwareSelection(w);
 imageLayout(w);InvalidateRect(layoutTop,nullptr,FALSE);InvalidateRect(mapBox,nullptr,FALSE);InvalidateRect(stepper,nullptr,FALSE);}
static void imageLayout(HWND w){if(imageLayingOut)return;imageLayingOut=true;RECT rc;GetClientRect(w,&rc);int width=MulDiv(rc.right,96,ui::dpi),height=MulDiv(rc.bottom,96,ui::dpi);
 const int viewHeight=height;const int rail=width<1040?184:236,x=rail+8,span=std::max(320,width-x-24),cx=x+20,inner=span-40,top=80;
 std::vector<std::pair<HWND,RECT>> positions;
 const auto place=[&](HWND c,int px,int py,int pw,int ph){RECT r{ui::d(px),ui::d(py),ui::d(px+std::max(pw,1)),ui::d(py+std::max(ph,1))};if(GetPropW(c,L"WaymarkField")){auto& fields=ui::fieldList();auto f=std::find_if(fields.begin(),fields.end(),[c](const auto& entry){return entry.first==c;});if(f==fields.end())fields.push_back({c,r});else f->second=r;const int line=ui::d(20);r={r.left+ui::d(9),r.top+(r.bottom-r.top-line)/2,r.right-ui::d(9),r.top+(r.bottom-r.top+line)/2};}positions.push_back({c,r});};
 const bool stacked=inner<800;const bool twoCompressionRows=inner<760;const int optionHeight=twoCompressionRows?208:168;const int m=mode();const bool jobView=job||resultShown,capture=m==1&&!jobView,verify=m==2&&!jobView,cloning=m==3&&!jobView,restoring=m==4&&!jobView,picking=restoring&&restoreStep==0,hardware=capture||cloning,disks=cloning||(restoring&&!picking),listed=verify||picking;
 const int captureSaveH=180;
 // One action row, in workflow order: Back or Cancel, the other steps, the main action last. It wraps to another row in a narrow window.
 const bool compactCapture=capture&&!fixWanted&&!GetWindowTextLengthW(statusBox);
 const int grow=capture?std::clamp(statusTextHeight((fixWanted?inner-220:inner)-62)-40,0,120):0; // the Capture banner grows with its detail
 const int captureBannerHeight=compactCapture?28:84+grow;
 const int captureMapY=98+captureBannerHeight+8;
 const bool captured=resultShown&&shown.state==1&&m==1;const bool longStatus=listed&&text(statusBox).find(L'\n')!=std::wstring::npos;statusInline=listed&&!longStatus;showBannerText();
 const auto wanted=[&](int id){switch(id){case 108:return restoring&&!picking;case 106:return job!=nullptr;case 105:return !jobView&&!picking;case 109:return resultShown;case 148:return resultShown&&!lastSha.empty();case 143:return captured&&!lastOutput.empty();case 149:return captured&&jobHasDisk&&ejectable(jobDisk);
   case 162:return resultShown&&shown.state==1&&(m==3||m==4)&&jobTarget!=MAXDWORD;case 166:return resultShown&&shown.state==1&&m==2&&!jobExport&&isWimgPath(text(sourceBox));case 147:return captured;case 142:return resultShown&&!captured;}return false;};
 std::vector<int> actionIds,actionWidths;for(int id:{108,106,105,109,148,143,149,162,166,147,142})if(wanted(id)){actionIds.push_back(id);actionWidths.push_back(std::max(id==105||id==106?200:96,ui::fitButton(GetDlgItem(w,id))));}
 std::vector<std::vector<size_t>> actionRows(1);{int used=0;for(size_t i=0;i<actionIds.size();++i){if(!actionRows.back().empty()&&used+8+actionWidths[i]>span){actionRows.emplace_back();used=0;}used+=(actionRows.back().empty()?0:8)+actionWidths[i];actionRows.back().push_back(i);}}
 const int bottomBar=actionIds.empty()?0:20+44*int(actionRows.size());actionFooterTop=viewHeight-bottomBar;
 ui::clearCards(w);
 place(ui::brandControl,24,16,40,40);
 int y=84;place(groupImages,26,y,rail-48,18);y+=24;
 for(int i:{1,4,2}){place(GetDlgItem(w,120+i),12,y,rail-24,40);y+=44;}
 y+=14;place(groupDisks,26,y,rail-48,18);y+=24;place(GetDlgItem(w,123),12,y,rail-24,40);
 place(heading,80,12,m==4&&!jobView?240:width-104,34);
 place(subtitle,80,48,width-104,23);place(stepper,x+span-430,14,430,32);
 auto show=[](HWND c,bool v){if(bool(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE)!=v)ShowWindow(c,v?SW_SHOWNA:SW_HIDE);};
 show(stepper,m==4&&!jobView);show(sourceBox,false);show(GetDlgItem(w,100),false);show(diskCombo,hardware);show(GetDlgItem(w,102),false);show(statusBox,!statusInline);show(GetDlgItem(w,161),capture);show(liveBox,cloning);show(namingHelp,false);
 const bool freeSpaceAvailable=capture&&captureIsLive(pick(diskCombo));
 show(intelligentBox,freeSpaceAvailable);
 for(auto c:{skipBox,verifyBox,compressionLabel,levelButtons[0],levelButtons[1],levelButtons[2],levelButtons[3],levelNote,commentBox,nameBox,patternBox,nameLabel,patternLabel,GetDlgItem(w,101)})show(c,capture);
 const bool wholeRestore=disks&&restoring&&!inPlace();
 show(destinationBox,capture||verify);show(targetCombo,disks);show(eraseBox,disks);show(zeroBox,disks);show(partsBox,disks&&restoring);show(growBox,disks&&restoring);show(partsList,disks&&restoring&&inPlace());show(mapBox,disks);show(layoutTop,true);show(imagesList,listed);show(progressCard,jobView);
 show(verifyRestoreBox,wholeRestore);EnableWindow(verifyRestoreBox,wholeRestore&&imageHasReference);
 const auto verifyRestoreLabel=imageHasReference?L"Verify before restore (extra read)":L"Verify before restore (no SHA-256)";
 if(text(verifyRestoreBox)!=verifyRestoreLabel)SetWindowTextW(verifyRestoreBox,verifyRestoreLabel);
 const bool libraryCompact=inner<(picking?790:652);
 const bool searchStacked=libraryCompact&&inner<(picking?422:326)+172; // the short toolbar keeps search on its row while search can be 160 DIP wide
 for(int id:{131,133,167})show(GetDlgItem(w,id),listed);
 show(GetDlgItem(w,132),listed&&!libraryCompact);show(GetDlgItem(w,134),picking&&!libraryCompact);show(GetDlgItem(w,136),picking);show(searchBox,listed);show(sourceLabel,hardware);show(destinationLabel,capture||verify||disks);
 // idle controls stay hidden: Cancel only while a job runs, Done / Save report / Open folder / Verify now only on its result
 for(int id:{108,106,105,109,148,143,149,162,166,147,142})show(GetDlgItem(w,id),wanted(id));show(actionFooter,!actionIds.empty());
 const int destinationTop=(stacked?(restoring?250+(inPlace()?136:0):180):144+(restoring?36+(inPlace()?136:0):0))+(wholeRestore?36:0);
 const int captureFixed=captureSaveH+12+optionHeight+12;
 const int progressH=progress_card::height(progressModel(),inner)+40;auto fixedFor=[&](int L,int M){return jobView?(L+28)+12+progressH+12:capture?(captureMapY+L+14)+12+captureFixed:verify?(L+100)+12:picking?(L+28)+12:restoring?(L+28)+12+(destinationTop+M+14)+12:(150+L+14)+12+(destinationTop+M+14)+12;};
 const int statusMin=listed?(longStatus?150:72):capture?12:140,avail=height-top-bottomBar,need=listed?196+statusMin+(libraryCompact?40:0):statusMin;compactLayout=avail-fixedFor(100,210)<need;const int L=compactLayout?66:100,M=compactLayout?2*66+10:2*100+10;
 height=std::max(height,top+fixedFor(L,M)+need+bottomBar);
 int flex=height-top-bottomBar-fixedFor(L,M),listH=listed?std::max(176,flex-statusMin):0;y=top;
 // When the page scrolls anyway, the image list shows every row, so there is one scrollbar instead of a list inside a page.
 if(listed&&height>viewHeight){RECT item{},head{};const int rowPx=ListView_GetItemRect(imagesList,0,&item,LVIR_BOUNDS)?int(item.bottom-item.top):ui::d(28);GetWindowRect(ListView_GetHeader(imagesList),&head);
  const int want=(searchStacked?90:50)+10+MulDiv(ListView_GetItemCount(imagesList)*rowPx+int(head.bottom-head.top)+ui::d(4),96,int(ui::dpi));if(want>listH){height+=want-listH;listH=want;}}
 imageContentHeight=height;imageScroll=std::clamp(imageScroll,0,height-viewHeight);SCROLLINFO scrolling{sizeof(scrolling),SIF_RANGE|SIF_PAGE|SIF_POS|SIF_DISABLENOSCROLL,0,height-1,(UINT)viewHeight,imageScroll,0};SetScrollInfo(w,SB_VERT,&scrolling,TRUE);
 if(listed){ui::card(w,x,y,span,listH);
  const int row=y+(searchStacked?50:10),toolbarWidth=(libraryCompact?326:picking?510:426)+(picking?96:0);
  place(searchBox,cx,y+10,searchStacked?inner:libraryCompact?inner-toolbarWidth-12:std::min(220,inner-toolbarWidth-12),34);
  int tx=cx+inner-toolbarWidth;
  for(auto [id,buttonWidth]:{std::pair<int,int>{131,114},{133,138},{132,100},{134,84},{167,74},{136,96}}){
   if((id==132&&libraryCompact)||(id==134&&(libraryCompact||!picking))||(id==136&&!picking))continue;
   place(GetDlgItem(w,id),tx,row,buttonWidth-4,32);tx+=buttonWidth;
  }
  const int listTop=searchStacked?90:50;
  place(imagesList,cx-8,y+listTop,inner+16,listH-listTop-10);y+=listH+12;}
 if(jobView){ui::card(w,x,y,span,L+28);place(layoutTop,cx,y+14,inner,L);y+=L+40;const int cardHeight=progressH-40;ui::card(w,x,y,span,cardHeight+40);place(progressCard,cx,y+20,inner,cardHeight);y+=cardHeight+52;}
 if(capture){
  bannerX=cx;bannerY=y+98;bannerW=inner;bannerBody=!compactCapture;bannerH=captureBannerHeight;
  const int mapY=y+captureMapY;
  ui::card(w,x,y,span,mapY-y+L+14);place(sourceLabel,cx,y+16,inner-130,22);place(diskCombo,cx,y+48,inner,360);place(GetDlgItem(w,161),cx+inner-114,y+8,114,32);
  place(banner,bannerX,bannerY,std::max(40,bannerW-(fixWanted?220:0)),bannerH);
  if(fixWanted)place(fixButton,bannerX+bannerW-212,bannerY+4,212,36);
  show(statusBox,!compactCapture);place(statusBox,cx+50,bannerY+40,(fixWanted?bannerW-220:bannerW)-62,compactCapture?1:40+grow);
  place(layoutTop,cx,mapY,inner,L);y=mapY+L+26;
 }
 if(capture){
  ui::card(w,x,y,span,captureSaveH);place(destinationLabel,cx,y+13,inner,22);
  const int pathY=y+128,nameY=y+43,patternY=nameY+42;
  const int browse=std::max(102,ui::fitButton(GetDlgItem(w,101)));
  place(destinationBox,cx,pathY,inner-browse-10,34);place(GetDlgItem(w,101),cx+inner-browse,pathY,browse,34);
  place(nameLabel,cx,nameY+6,62,22);place(nameBox,cx+66,nameY,inner-66,34);
  place(patternLabel,cx,patternY+6,62,22);place(patternBox,cx+66,patternY,inner-66,34);
  y+=captureSaveH+12;
 }
 if(capture){
  ui::card(w,x,y,span,optionHeight);
  place(compressionLabel,cx,y+9,inner,22);
  const int columns=twoCompressionRows?2:4;
  const int step=(inner-(columns-1)*6)/columns;
  for(int i=0;i<4;++i)place(levelButtons[i],cx+(i%columns)*(step+6),y+34+(i/columns)*40,step,34);
  const int optionsY=y+(twoCompressionRows?136:96);
  place(levelNote,cx,optionsY-24,inner,22);
  const int first=twoCompressionRows?inner-260:inner/2-8, second=cx+first+16;
  if(freeSpaceAvailable)place(intelligentBox,cx,optionsY,first,28);
  place(commentBox,freeSpaceAvailable?second:cx,optionsY-1,freeSpaceAvailable?inner-first-16:inner,34);
  place(skipBox,cx,optionsY+36,first,28);
  place(verifyBox,second,optionsY+36,inner-first-16,28);
  y+=optionHeight+12;
 }
 if(verify){ui::card(w,x,y,span,L+100);place(layoutTop,cx,y+14,inner,L);place(destinationLabel,cx,y+L+24,inner,22);place(destinationBox,cx,y+L+52,inner,34);y+=L+112;}
 if(cloning){ui::card(w,x,y,span,150+L+14);place(sourceLabel,cx,y+16,inner,22);place(diskCombo,cx,y+48,inner,360);place(liveBox,cx,y+106,inner,28);place(layoutTop,cx,y+150,inner,L);y+=150+L+26;}
 if(restoring){ui::card(w,x,y,span,L+28);place(layoutTop,cx,y+14,inner,L);y+=L+40;} // the selected image (both steps)
 if(disks){ui::card(w,x,y,span,destinationTop+M+14);place(destinationLabel,cx,y+15,inner,22);place(targetCombo,cx,y+48,inner,360);place(eraseBox,cx,y+106,stacked?inner:370,28);place(zeroBox,stacked?cx:cx+380,y+(stacked?142:106),stacked?inner:inner-380,28);if(restoring){place(partsBox,cx,y+(stacked?178:140),stacked?inner:460,28);place(growBox,stacked?cx:cx+470,y+(stacked?214:140),stacked?inner:inner-470,28);place(partsList,cx,y+(stacked?250:176),inner,126);if(wholeRestore)place(verifyRestoreBox,cx,y+(stacked?250:176),inner,28);}place(mapBox,cx,y+destinationTop,inner,M);y+=destinationTop+M+26;}
 if(!capture){const int bottom=height-bottomBar-12,h=std::max(statusInline?72:140,bottom-y); /* at least three lines of status text; the page scrolls */ui::card(w,x,y,span,h);bannerX=cx;bannerY=y+14;bannerW=inner;
  // disk pages (clone, restore destination): the short detail goes inside the banner; results and image lists keep their text area
  const std::wstring detail=text(statusBox);bannerBody=!statusInline&&!jobView&&(cloning||restoring);bannerH=44;if(bannerBody)bannerH=std::min(h-28,44+22*(2+int(std::count(detail.begin(),detail.end(),L'\n')))+8);
  place(banner,bannerX,bannerY,std::max(40,bannerW-(fixWanted?220:0)),bannerH);if(fixWanted)place(fixButton,bannerX+bannerW-212,bannerY+4,212,36);
  if(bannerBody)place(statusBox,cx+50,bannerY+40,(fixWanted?bannerW-220:bannerW)-62,bannerH-48);else place(statusBox,cx,y+66,inner,statusInline?1:std::max(20,h-78));}
 for(size_t row=0;row<actionRows.size();++row){int bx=capture?x+span-actionWidths.front():x;const int by=viewHeight-52-int(actionRows.size()-1-row)*44+imageScroll;for(size_t i:actionRows[row]){place(GetDlgItem(w,actionIds[i]),bx,by,actionWidths[i],38);bx+=actionWidths[i]+8;}}
 const int offset=ui::d(imageScroll);for(auto& position:positions)OffsetRect(&position.second,0,-offset);for(auto& card:ui::cardList())if(card.first==w)OffsetRect(&card.second,0,-offset);for(auto& field:ui::fieldList())if(GetParent(field.first)==w)OffsetRect(&field.second,0,-offset);bannerY-=imageScroll;
 constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS;
 // Scrolled content must not paint over the sticky footer: each placed control clips the siblings above it (the footer and
 // its buttons are raised to the top below; the status text and fix button sit above the banner they are drawn in).
 for(const auto& position:positions){const LONG_PTR style=GetWindowLongPtrW(position.first,GWL_STYLE);if(!(style&WS_CLIPSIBLINGS))SetWindowLongPtrW(position.first,GWL_STYLE,style|WS_CLIPSIBLINGS);}
 for(HWND above:{statusBox,fixButton})SetWindowPos(above,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
 HDWP pending=BeginDeferWindowPos(int(positions.size()));for(const auto& position:positions){if(!pending)break;const auto& r=position.second;pending=DeferWindowPos(pending,position.first,nullptr,r.left,r.top,std::max(1,int(r.right-r.left)),std::max(1,int(r.bottom-r.top)),flags);}
 const bool placed=pending&&EndDeferWindowPos(pending);if(!placed)for(const auto& position:positions){const auto& r=position.second;SetWindowPos(position.first,nullptr,r.left,r.top,std::max(1,int(r.right-r.left)),std::max(1,int(r.bottom-r.top)),flags);}

 if(listed)ui::fitColumns(imagesList);if(disks&&restoring&&inPlace())ui::fitColumns(partsList);
 // The footer covers the card pixels exactly (d(x+span), not d(x)+d(span)) to the client bottom; no bit copy, or the old buttons' pixels move with it.
 SetWindowPos(actionFooter,HWND_TOP,ui::d(x),ui::d(actionFooterTop),ui::d(x+span)-ui::d(x),rc.bottom-ui::d(actionFooterTop),SWP_NOACTIVATE|SWP_NOCOPYBITS);for(int id:actionIds)SetWindowPos(GetDlgItem(w,id),HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
 // Not ui::laidOut: WS_CLIPCHILDREN keeps InvalidateRect off the children, and this layout flips button props (WaymarkGlyphOnly) that need a repaint. Paint now, before WM_SIZE returns.
 ui::composite(w,!IsWindowVisible(imagesList)&&!IsWindowVisible(partsList));imageLayingOut=false;RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);}
// Wheel, scrollbar and focus move the page with ui::scrollBy (no relayout per step); imageLayout still places at y-scroll on size and content changes. The action footer stays put.
static void scrollImage(HWND w,int requested){
 RECT client{};GetClientRect(w,&client);const int next=std::clamp(requested,0,std::max(0,imageContentHeight-MulDiv(client.bottom,96,ui::dpi))),shift=imageScroll-next,delta=ui::d(imageScroll)-ui::d(next);if(!shift)return;
 imageScroll=next;bannerY+=shift;ui::scrollBy(w,-delta,pinnedAction);
 SCROLLINFO info{sizeof(info),SIF_POS};info.nPos=next;SetScrollInfo(w,SB_VERT,&info,TRUE);
}
static LRESULT CALLBACK window(HWND w,UINT m,WPARAM a,LPARAM b){if(m==WM_CTLCOLORSTATIC&&bannerBody&&HWND(b)==statusBox)return statusTint(HDC(a));if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;switch(m){case WM_CREATE:{ui::init(w);ui::surface(w);actionFooter=ui::canvasText(w,L"",214,nullptr,SS_OWNERDRAW|SS_NOTIFY|WS_CLIPSIBLINGS);heading=ui::canvasText(w,L"WayDisk",1,ui::title);subtitle=ui::canvasText(w,L"",2);ui::secondary(subtitle);groupImages=ui::canvasText(w,L"Images",6,ui::captionFont);groupDisks=ui::canvasText(w,L"Disks",7,ui::captionFont);ui::secondary(groupImages);ui::secondary(groupDisks);
 for(int i=1;i<Operations;++i){const wchar_t* labels[]={L"",L"Capture disk",L"Verify image",L"Clone disks",L"Restore image"};SetPropW(ui::button(w,labels[i],120+i,i==operation),L"WaymarkNav",(HANDLE)1);const int resources[]={102,107,133,134,109};operationIcons[i]=ui::icon(resources[i],20);if(!operationIcons[i]){const SHSTOCKICONID stock[]={SIID_DOCASSOC,SIID_DRIVEFIXED,SIID_SHIELD,SIID_DRIVENET,SIID_DRIVEREMOVE};SHSTOCKICONINFO icon{sizeof(icon)};if(SUCCEEDED(SHGetStockIconInfo(stock[i],SHGSI_ICON|SHGSI_SMALLICON,&icon))){operationIcons[i]=icon.hIcon;ownedOperationIcon[i]=true;}}}
 sourceLabel=ui::text(w,L"",3,ui::section);sourceBox=edit(w,201);destinationLabel=ui::text(w,L"",4,ui::section);destinationBox=edit(w,202);nameLabel=ui::text(w,L"Name",206);nameBox=edit(w,204);patternLabel=ui::text(w,L"Pattern",207);patternBox=edit(w,205);namingHelp=ui::text(w,L"",208,ui::captionFont);ui::secondary(namingHelp);
 ui::button(w,L"Other image...",100);ui::button(w,L"Choose...",101);ui::button(w,L"Refresh disks",102);ui::button(w,L"Test speed",161);liveBox=CreateWindowW(L"BUTTON",L"Live clone (copy a mounted or running disk)",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)112,nullptr,nullptr);SendMessageW(liveBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 compressionLabel=ui::text(w,L"Compression",210);
 for(int i=0;i<4;++i)levelButtons[i]=ui::button(w,L"",171+i);
 levelNote=ui::text(w,L"",175,ui::captionFont);ui::secondary(levelNote);
 intelligentBox=CreateWindowW(L"BUTTON",L"Skip free file-system space (recommended)",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)116,nullptr,nullptr);SendMessageW(intelligentBox,WM_SETFONT,(WPARAM)ui::body,FALSE);SendMessageW(intelligentBox,BM_SETCHECK,BST_CHECKED,0);
 commentBox=edit(w,211);SendMessageW(commentBox,EM_SETCUEBANNER,TRUE,(LPARAM)L"Comment (optional)");SendMessageW(commentBox,EM_LIMITTEXT,255,0);
 eraseBox=CreateWindowW(L"BUTTON",L"Erase disk first (remove its old partitions)",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)117,nullptr,nullptr);SendMessageW(eraseBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 partsBox=CreateWindowW(L"BUTTON",L"Restore only the ticked partitions, in place",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)163,nullptr,nullptr);SendMessageW(partsBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 growBox=CreateWindowW(L"BUTTON",L"Grow the last partition to fill the disk",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)165,nullptr,nullptr);SendMessageW(growBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 verifyRestoreBox=CreateWindowW(L"BUTTON",L"Verify before restore",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)168,nullptr,nullptr);SendMessageW(verifyRestoreBox,WM_SETFONT,(WPARAM)ui::body,FALSE);ui::toggle(verifyRestoreBox);
 partsList=CreateWindowExW(0,WC_LISTVIEWW,L"Partitions to restore",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_NOSORTHEADER|LVS_SINGLESEL,0,0,1,1,w,(HMENU)164,nullptr,nullptr);SendMessageW(partsList,WM_SETFONT,(WPARAM)ui::body,FALSE);
 ListView_SetExtendedListViewStyle(partsList,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);{const wchar_t*names[]={L"Partition",L"Size",L"Position"};const int widths[]={260,140,160};for(int i=0;i<3;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.cx=ui::d(widths[i]);c.pszText=const_cast<wchar_t*>(names[i]);ListView_InsertColumn(partsList,i,&c);}}
 zeroBox=CreateWindowW(L"BUTTON",L"Also write zeros over the whole disk (slow)",WS_CHILD|WS_TABSTOP|WS_DISABLED|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)118,nullptr,nullptr);SendMessageW(zeroBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 skipBox=CreateWindowW(L"BUTTON",L"Skip unreadable sectors (zeros, listed in the report)",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)114,nullptr,nullptr);SendMessageW(skipBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 verifyBox=CreateWindowW(L"BUTTON",L"Verify the image after capture",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)160,nullptr,nullptr);SendMessageW(verifyBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
 diskCombo=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,0,0,1,1,w,(HMENU)104,nullptr,nullptr);SendMessageW(diskCombo,WM_SETFONT,(WPARAM)ui::body,FALSE);
 targetCombo=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,0,0,1,1,w,(HMENU)111,nullptr,nullptr);SendMessageW(targetCombo,WM_SETFONT,(WPARAM)ui::body,FALSE);for(auto c:{diskCombo,targetCombo}){SetWindowTheme(c,L"CFD",nullptr);SendMessageW(c,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(40));SendMessageW(c,CB_SETITEMHEIGHT,0,ui::d(60));}
 ui::button(w,L"‹  Back",108);ui::button(w,L"Capture image",105,true);ui::button(w,L"Cancel",106);ui::button(w,L"Save report...",109);ui::button(w,L"Done",142,true);ui::button(w,L"Open folder",143);ui::button(w,L"Capture next card",147,true);ui::button(w,L"Copy SHA",148);ui::button(w,L"Eject card",149);ui::button(w,L"Check Windows",162);ui::button(w,L"Export as VHD",166);EnableWindow(GetDlgItem(w,106),FALSE);EnableWindow(GetDlgItem(w,109),FALSE);
 mapBox=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_CLIPSIBLINGS|SS_OWNERDRAW|SS_NOTIFY,0,0,1,1,w,(HMENU)113,nullptr,nullptr);layoutTop=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_CLIPSIBLINGS|SS_OWNERDRAW|SS_NOTIFY,0,0,1,1,w,(HMENU)119,nullptr,nullptr);addLayoutTip(w,mapBox);addLayoutTip(w,layoutTop);
 imagesList=CreateWindowExW(0,WC_LISTVIEWW,L"Waymark images",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)130,nullptr,nullptr);ListView_SetExtendedListViewStyle(imagesList,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP|LVS_EX_INFOTIP);SendMessageW(imagesList,WM_SETFONT,(WPARAM)ui::body,FALSE);ui::modern(imagesList);
 loadImageIcons();
 {const wchar_t*columns[]={L"Name",L"Captured",L"Disk size",L"Image size",L"Comment"};for(int c=0;c<5;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.pszText=const_cast<wchar_t*>(columns[c]);col.cx=120;ListView_InsertColumn(imagesList,c,&col);}}
 {const struct{const wchar_t*name;int id;wchar_t glyph;}tools[]={{L"Add folder",131,0xE8F4},{L"Open image",133,0xE8E5},{L"Refresh",132,0xE72C},{L"Verify",134,0xE73E},{L"More",167,0xE712}};HWND tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,0,0,0,0,w,nullptr,nullptr,nullptr);
  for(auto&t:tools){HWND button=ui::button(w,t.name,t.id);SetPropW(button,L"WaymarkGlyph",(HANDLE)(INT_PTR)t.glyph);TTTOOLINFOW tip{};tip.cbSize=sizeof(tip);tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=w;tip.uId=UINT_PTR(button);tip.lpszText=const_cast<wchar_t*>(t.name);SendMessageW(tips,TTM_ADDTOOLW,0,LPARAM(&tip));}
  ui::button(w,L"Restore",136,true);searchBox=edit(w,138);SendMessageW(searchBox,EM_SETCUEBANNER,TRUE,(LPARAM)L"Search images");}statusBox=edit(w,203,true);ui::autoScroll(statusBox);for(auto c:{eraseBox,zeroBox,intelligentBox,skipBox,liveBox,verifyBox,partsBox,growBox})ui::toggle(c);ui::polishList(imagesList);ui::polishList(partsList);banner=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|SS_OWNERDRAW,0,0,1,1,w,(HMENU)140,nullptr,nullptr);progressCard=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_CLIPSIBLINGS|SS_OWNERDRAW,0,0,1,1,w,(HMENU)141,nullptr,nullptr);stepper=CreateWindowW(L"STATIC",L"Steps",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)145,nullptr,nullptr);
 fixButton=ui::button(w,L"Restart as administrator",146);{DEV_BROADCAST_DEVICEINTERFACE_W filter{sizeof(filter),DBT_DEVTYP_DEVICEINTERFACE};filter.dbcc_classguid=diskInterface;RegisterDeviceNotificationW(w,&filter,DEVICE_NOTIFY_WINDOW_HANDLE);}ShowWindow(fixButton,SW_HIDE);DragAcceptFiles(w,TRUE);for(UINT message:{UINT(WM_DROPFILES),UINT(WM_COPYDATA),UINT(0x0049)})ChangeWindowMessageFilterEx(w,message,MSGFLT_ALLOW,nullptr); /* drops from a non-elevated Explorer */namingEdit=true;SetWindowTextW(nameBox,L"");SendMessageW(nameBox,EM_SETCUEBANNER,TRUE,(LPARAM)L"Optional");SetWindowTextW(patternBox,image_naming::defaultPattern);try{imageRunId=image_naming::randomId();}catch(const std::exception&){}namingEdit=false;for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))SetWindowSubclass(c,imageFocusProc,22,0);modeChanged(w);return 0;}
 case WM_SIZE:imageLayout(w);return 0;
 case WM_VSCROLL:{SCROLLINFO info{sizeof(info),SIF_ALL};GetScrollInfo(w,SB_VERT,&info);int position=imageScroll;switch(LOWORD(a)){case SB_TOP:position=0;break;case SB_BOTTOM:position=imageContentHeight;break;case SB_LINEUP:position-=28;break;case SB_LINEDOWN:position+=28;break;case SB_PAGEUP:position-=int(info.nPage);break;case SB_PAGEDOWN:position+=int(info.nPage);break;case SB_THUMBTRACK:position=info.nTrackPos;break;}imageStop(w);scrollImage(w,position);return 0;}
 case WM_MOUSEWHEEL:{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);RECT client{};GetClientRect(w,&client);imageGlide=std::clamp((imageGliding?imageGlide:imageScroll)-imageWheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,MulDiv(client.bottom,96,int(ui::dpi))),0,std::max(0,imageContentHeight-MulDiv(client.bottom,96,int(ui::dpi))));if(GET_WHEEL_DELTA_WPARAM(a)%WHEEL_DELTA==0&&ui::glideOn()){imageGliding=true;SetTimer(w,23,15,nullptr);}else scrollImage(w,imageGlide);return 0;}
 case WM_APP+9:ui::notify(w,L"WayDisk",L"Image folder settings could not be saved",
  a?L"WayDisk is using the settings from the portable drive.":L"The local settings could not be written.",TD_WARNING_ICON);return 0;
 case WM_APP+8:if(IsWindow(HWND(b))&&GetParent(HWND(b))==w&&!pinnedAction(HWND(b))){RECT r{},view{};GetWindowRect(HWND(b),&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);GetClientRect(w,&view);view.bottom=ui::d(actionFooterTop);int position=imageScroll;if(r.top<0)position+=MulDiv(r.top-8,96,ui::dpi);else if(r.bottom>view.bottom)position+=MulDiv(r.bottom-view.bottom+8,96,ui::dpi);imageStop(w);scrollImage(w,position);}return 0;
 case WM_NOTIFY:{if(LRESULT drawn=0;ui::customDraw(b,drawn))return drawn;auto n=reinterpret_cast<NMHDR*>(b);if(n->hwndFrom==partsList&&n->code==LVN_ITEMCHANGED&&!job){resetReview(w);InvalidateRect(mapBox,nullptr,FALSE);return 0;}if(n->code==TTN_GETDISPINFOW&&n->hwndFrom==layoutTip){static std::wstring tipText;tipText=hoverBox>=0&&size_t(hoverBox)<hitBoxes.size()?hitBoxes[size_t(hoverBox)].tip:L"";reinterpret_cast<NMTTDISPINFOW*>(b)->lpszText=tipText.data();return 0;}if(n->idFrom==130&&!job)return imagesNotify(n);break;}
 case WM_DEVICECHANGE:if(a==DBT_DEVICEARRIVAL||a==DBT_DEVICEREMOVECOMPLETE)SetTimer(w,2,500,nullptr);return TRUE; // settle, then refresh once
 case WM_MEASUREITEM:{auto item=reinterpret_cast<MEASUREITEMSTRUCT*>(b);if(item->CtlID==104||item->CtlID==111){item->itemHeight=item->itemID==UINT(-1)?ui::d(40):ui::d(60);return TRUE;}break;}
 case WM_DROPFILES:{wchar_t path[32768]{};auto drop=reinterpret_cast<HDROP>(a);const bool got=DragQueryFileW(drop,0,path,32768)>0;DragFinish(drop);if(!got||job)return 0;
  const DWORD at=GetFileAttributesW(path);if(!(at!=INVALID_FILE_ATTRIBUTES&&(at&FILE_ATTRIBUTE_DIRECTORY))&&!droppable(path)){status(toneWarn,L"Not a disk image: "+fs::path(path).filename().wstring(),L"Drop a Waymark image (.wimg), a raw disk image (.img, .raw, .dd, .bin) or a folder that holds images.");return 0;}resultShown=false;
  if(at!=INVALID_FILE_ATTRIBUTES&&(at&FILE_ATTRIBUTE_DIRECTORY)){addImageFolder(path);if(mode()!=2&&mode()!=4)operation=4;modeChanged(w);return 0;}
  if(mode()!=2&&mode()!=4)operation=4;modeChanged(w);addImageFolder(fs::path(path).parent_path().wstring());refreshImages();SetWindowTextW(sourceBox,path);fillImagesList();return 0;}
 case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);if(item->CtlID==104||item->CtlID==111){ui::buffered(item,drawDiskItem);return TRUE;}if(item->CtlID==140){ui::buffered(item,drawBanner);return TRUE;}if(item->CtlID==141){ui::buffered(item,drawProgress);return TRUE;}if(item->CtlID==145){ui::buffered(item,drawStepper);return TRUE;}}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(b)->hwndItem==actionFooter){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(b),[](DRAWITEMSTRUCT*d){RECT r=d->rcItem;FillRect(d->hDC,&r,ui::highContrast?GetSysColorBrush(COLOR_WINDOW):ui::canvas);RECT line{r.left,r.top,r.right,r.top+1};HBRUSH h=CreateSolidBrush(ui::hairline());FillRect(d->hDC,&line,h);DeleteObject(h);});return TRUE;}if(reinterpret_cast<DRAWITEMSTRUCT*>(b)->CtlID==113||reinterpret_cast<DRAWITEMSTRUCT*>(b)->CtlID==119){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(b),drawMap);return TRUE;}if(ui::drawButton(b)){auto p=reinterpret_cast<DRAWITEMSTRUCT*>(b);if(p->CtlID>=120&&p->CtlID<120+Operations){int i=int(p->CtlID)-120;if(operationIcons[i])DrawIconEx(p->hDC,p->rcItem.left+ui::d(14),p->rcItem.top+(p->rcItem.bottom-p->rcItem.top-ui::d(20))/2,operationIcons[i],ui::d(20),ui::d(20),0,nullptr,DI_NORMAL);}return TRUE;}break;case WM_CTLCOLORSTATIC:if(HWND(b)==actionFooter)return (LRESULT)ui::canvas;return ui::color((HDC)a,(HWND)b);
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))break;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE: // High Contrast on or off: new colours, and the stock drop-down in High Contrast
  SendMessageW(w,WM_DPICHANGED,MAKEWPARAM(ui::dpi,ui::dpi),0);RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);loadImageIcons();for(auto c:{diskCombo,targetCombo}){SendMessageW(c,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(40));SendMessageW(c,CB_SETITEMHEIGHT,0,ui::d(60));}imageLayout(w);return 0;
 case WM_GETMINMAXINFO:((MINMAXINFO*)b)->ptMinTrackSize={ui::d(900),ui::d(440)};return 0;
 case WM_COMMAND:{int id=LOWORD(a),event=HIWORD(a);if(id>120&&id<120+Operations&&event==BN_CLICKED&&!job){operation=id-120;resultShown=false;modeChanged(w);return 0;}if((id==104||id==111)&&event==CBN_SELCHANGE&&!job){if(id==104)followDisk(w);else showHardwareSelection(w);return 0;}if((id==204||id==205)&&event==EN_CHANGE&&!job&&!namingEdit&&namingMode()){applyImageNaming(w,true);return 0;}if(id==138&&event==EN_CHANGE){imageFilter=text(searchBox);fillImagesList(false);return 0;}if((id==201||id==202)&&event==EN_CHANGE&&!job){if(id==201||!namingEdit)resetReview(w);if(id==201&&(mode()==2||mode()==4)){loadImageLayout(text(sourceBox));if(mode()==4&&restoreStep==0)showHardwareSelection(w);if(mode()==2)verifyStatus();InvalidateRect(mapBox,nullptr,FALSE);InvalidateRect(layoutTop,nullptr,FALSE);}if(id==202&&!namingEdit&&namingMode()){savedImageDestination=text(destinationBox);manualSaveFolder=true;try{auto path=fullPath(savedImageDestination);if(normalFilePath(path))namingFolder=fs::path(path).parent_path().wstring();}catch(const std::exception&){}showHardwareSelection(w);}return 0;}if(event!=BN_CLICKED)return 0;
  if(id==106&&job){if(!job->cancel&&!confirmStop(w))return 0;if(!job)return 0; /* it finished while the dialog was open */job->cancel=true;status(toneWarn,L"Cancelling...",L"Waiting for the current read or write to finish. A disk being written is left incomplete; there is no rollback.");return 0;}if(job)return 0;
  switch(id){
   case 131:{std::wstring folder;if(pickFolder(w,folder)){addImageFolder(folder);refreshImages();}break;}case 132:refreshImages();break;
   case 133:choose(w,false);if(!text(sourceBox).empty()){addImageFolder(fs::path(text(sourceBox)).parent_path().wstring());refreshImages();}break;
   case 134:if(!text(sourceBox).empty()){operation=2;modeChanged(w);}break;case 136:if(mode()==4&&restoreStep==0)start(w);break;case 108:setRestoreStep(w,0);break;
   case 167:{auto menu=CreatePopupMenu();if(!menu)break;auto p=imageRowParam(ListView_GetNextItem(imagesList,-1,LVNI_SELECTED));
    if(!(GetWindowLongPtrW(GetDlgItem(w,132),GWL_STYLE)&WS_VISIBLE))AppendMenuW(menu,MF_STRING,132,L"Refresh");
    if(mode()==4&&!(GetWindowLongPtrW(GetDlgItem(w,134),GWL_STYLE)&WS_VISIBLE))AppendMenuW(menu,MF_STRING|(text(sourceBox).empty()?MF_GRAYED:0),134,L"Verify image");
    AppendMenuW(menu,MF_STRING|(p>=0?0:MF_GRAYED),137,L"Copy details");
    AppendMenuW(menu,MF_STRING|(p!=LPARAM(INT_MIN)?0:MF_GRAYED),135,L"Remove from list (keep files)");
    RECT anchor{};GetWindowRect(GetDlgItem(w,167),&anchor);const auto choice=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY,anchor.left,anchor.bottom,w,nullptr);DestroyMenu(menu);if(choice)SendMessageW(w,WM_COMMAND,MAKEWPARAM(choice,BN_CLICKED),0);break;}
   case 135:{auto p=imageRowParam(ListView_GetNextItem(imagesList,-1,LVNI_SELECTED));const std::wstring folder=p!=LPARAM(INT_MIN)&&p<0&&size_t(-p-1)<imageFolderRows.size()?imageFolderRows[size_t(-p-1)]:p>=0&&size_t(p)<imageEntries.size()?imageEntries[size_t(p)].folder:L"";
    if(folder.empty()){status(toneInfo,L"Select a folder or an image first",L"Remove takes that image or folder off this list.");break;}
    if(p>=0){const auto image=imageEntries[size_t(p)];removeImage(image.path);if(!_wcsicmp(text(sourceBox).c_str(),image.path.c_str()))SetWindowTextW(sourceBox,L"");refreshImages();status(toneInfo,L"Removed "+image.name+L" from the list",image.path+L"\r\nThe file was not deleted. Add folder on "+leafName(folder)+L" brings it back.");break;}
    removeImageFolder(folder);if(!_wcsicmp(fs::path(text(sourceBox)).parent_path().wstring().c_str(),folder.c_str()))SetWindowTextW(sourceBox,L"");refreshImages();status(toneInfo,L"Removed "+leafName(folder)+L" from the list",folder+L"\r\nNo files were deleted. Add folder brings it back.");break;} // only forgets the folder; image files are never deleted
   case 100:choose(w,false);break;case 101:if(mode()==1)chooseSaveDrive(w);else choose(w,true);break;case 161:testSpeed(w);break;case 102:case 112:listOffline(w);break;case 117:if(SendMessageW(eraseBox,BM_GETCHECK,0,0)!=BST_CHECKED)SendMessageW(zeroBox,BM_SETCHECK,BST_UNCHECKED,0);EnableWindow(zeroBox,SendMessageW(eraseBox,BM_GETCHECK,0,0)==BST_CHECKED);resetReview(w);InvalidateRect(mapBox,nullptr,FALSE);break;case 118:resetReview(w);InvalidateRect(mapBox,nullptr,FALSE);break;case 116:showLevel();break;case 171:case 172:case 173:case 174:selectedCompression=id-171;showLevel();break;
   case 163:{const bool only=inPlace();for(auto c:{eraseBox,zeroBox,growBox}){if(only)SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);EnableWindow(c,!only&&(c!=zeroBox||SendMessageW(eraseBox,BM_GETCHECK,0,0)==BST_CHECKED));}SetWindowTextW(GetDlgItem(w,105),restoreAction());resetReview(w);showHardwareSelection(w);imageLayout(w);break;} // in place: nothing else on the disk is written
   case 165:case 168:resetReview(w);break;case 105:start(w);break;case 109:saveReport(w);break;case 142:resultShown=false;imageLayout(w);if(mode()==4)showHardwareSelection(w);break;
   case 143:if(!lastOutput.empty())ShellExecuteW(w,nullptr,L"explorer.exe",(L"/select,\""+lastOutput+L"\"").c_str(),nullptr,SW_SHOWNORMAL);break;
   case 147:resultShown=false;imageLayout(w);status(toneInfo,L"Insert the next card",L"It is selected here when Windows reports it. The folder, file name pattern and options stay the same.");break;
   case 148:if(!copyText(w,lastSha))ui::notify(w,dialogTitle,L"Could not copy the SHA-256",L"Try copying it again.");break;
   case 166:exportNext=true;resultShown=false;imageLayout(w);start(w);break;
   case 162:{std::wstring windows;std::vector<target_lock::Volume> volumes;if(!jobIdentity.empty()&&!sameDisk(jobTarget,jobIdentity)){status(toneWarn,L"The restored disk was changed",L"Disk "+std::to_wstring(jobTarget)+L" is now another disk. Reconnect the restored disk, or open Windows Recovery from Home and select its Windows there.");break;}
    if(!target_lock::volumesOn(jobTarget,volumes)){status(toneWarn,L"Cannot identify the restored Windows",L"Volume discovery did not finish. Open Windows Recovery from Support Tools and select Windows there.");break;}for(auto&v:volumes)if(!v.letter.empty()&&GetFileAttributesW((v.letter+L"\\Windows\\System32\\ntoskrnl.exe").c_str())!=INVALID_FILE_ATTRIBUTES){windows=v.letter+L"\\Windows";break;}
    wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);const auto recovery=(fs::path(self).parent_path()/L"WaymarkWindowsRecovery.exe").wstring();const auto args=windows.empty()?std::wstring():L"--windows \""+windows+L"\"";
    if(tool_links::open(w,recovery,args,L"Windows Recovery"))status(toneInfo,windows.empty()?L"Opened Windows Recovery":L"Opened Windows Recovery on "+windows,L"Its checks show whether this Windows can start and suggest the repair that fits.");break;}
   case 137:{auto p=imageRowParam(ListView_GetNextItem(imagesList,-1,LVNI_SELECTED));if(p>=0&&size_t(p)<imageEntries.size()){const auto&entry=imageEntries[size_t(p)];if(copyText(w,imageDetails(entry)))status(toneInfo,L"Copied the details of "+entry.name,L"Name, capture date, size and SHA-256 are on the clipboard.");else status(toneWarn,L"Could not copy the image details",L"Close any program using the clipboard and try again.");}break;}
   case 149:{if(!sameDisk(jobDisk.state.number,jobDisk.state.identity)){jobHasDisk=false;imageLayout(w);status(toneWarn,L"The card is no longer connected",L"Disk "+std::to_wstring(jobDisk.state.number)+L" is now another disk, so nothing was ejected. Use Safely Remove Hardware for the card.");break;}
    auto why=ejectDisk(jobDisk.state.number);if(why.empty()){jobHasDisk=false;imageLayout(w);}status(why.empty()?toneGood:toneWarn,why.empty()?L"Card ejected":L"Windows did not eject the card",why.empty()?L"You can remove it now.":why);break;}
   case 146:if(fixRelease){if(ui::ask(w,dialogTitle,L"Release the drive?",L"Windows closes every file that programs have open on this USB or SD drive, then Waymark locks it and starts again. A program with unsaved changes in a file on the drive loses them.\n\nNothing on the drive is changed.",L"",{IDYES,L"Release the drive and retry"},L"Cancel")==IDYES){releaseNext=true;start(w);}break;}if(ui::restartElevated())DestroyWindow(w);break;
   case IDOK:if(mode()==4&&restoreStep==0&&GetFocus()==imagesList&&!text(sourceBox).empty())setRestoreStep(w,1);break;}return 0;}
 case WM_TIMER:if(a==23){const int before=imageScroll;scrollImage(w,ui::glideStep(imageScroll,imageGlide));if(imageScroll==imageGlide||imageScroll==before)imageStop(w);return 0;}if(a==3){finishImageScan(w);return 0;}if(a==4){finishHardwareScan(w);return 0;}if(a==2){KillTimer(w,2);devicesChanged(w);return 0;}if(job && job->done.load()){SendMessageW(w,WM_APP+1,0,0);return 0;}if(job){shown.phase=job->progress.phase;shown.total=job->progress.total.load();shown.done=job->progress.done.load();shown.read=job->progress.read.load();shown.ms=GetTickCount64()-job->started;progress_card::taskbarProgress(w,shown.done,shown.total,TBPF_NORMAL);SetWindowTextW(progressCard,progressLine(shown.phase,shown.done,shown.total,shown.ms).c_str()); /* read by screen readers */InvalidateRect(progressCard,nullptr,FALSE);InvalidateRect(layoutTop,nullptr,FALSE);}return 0;
 case WM_APP+7:{
  std::unique_ptr<SpeedResult> result(reinterpret_cast<SpeedResult*>(b));
  if(speedWorker.joinable())speedWorker.join();
  EnableWindow(GetDlgItem(w,161),TRUE);
  const auto* disk=pick(diskCombo);
  if(!job&&mode()==1&&disk){
   showHardwareSelection(w);
   if(disk->state.number==DWORD(a)&&disk->state.identity==result->identity){
    measuredSpeed=*result;showLevel();
    if(statusHeadline!=L"Choose a folder on another disk")status(toneInfo,L"Read speed",result->message);
   }
  }
  return 0;}
 case WM_APP+1:if(job && job->done.load()){KillTimer(w,1);if(job->worker.joinable())job->worker.join();auto result=std::move(job->result);
  auto completed=std::move(job);shown.ms=GetTickCount64()-completed->started;shown.state=result.success?1:2;if(result.success&&shown.total)shown.done=shown.total;
  if(mode()==3||mode()==4)completeJobRow(result);
  if(result.success&&mode()==1){++captureSequence;imageRunId=image_naming::randomId();namingEdit=true;SetWindowTextW(destinationBox,L"");namingEdit=false;savedImageDestination.clear();if(!lastOutput.empty())addImageFolder(fs::path(lastOutput).parent_path().wstring());} // the next card gets a fresh file name
  static const wchar_t*passed[]={L"",L"Capture complete",L"Image is intact",L"Clone complete",L"Restore complete"},*failed[]={L"",L"Capture failed",L"Verification failed",L"Clone failed",L"Restore failed"};
  std::wstring headline=jobExport?(result.success?L"VHD exported":result.cancelled?L"Cancelled":L"VHD export failed"):result.success?passed[mode()]:result.cancelled?L"Cancelled":failed[mode()];
   if(result.incomplete)headline=mode()==4?L"Restore destination incomplete":L"Clone destination incomplete";
   const bool fingerprintOnly=result.success&&mode()==2&&result.message.rfind(L"Read completed. SHA-256 fingerprint",0)==0; /* a raw image with no reference was hashed, not checked */
   if(fingerprintOnly&&!jobExport)headline=L"Fingerprint calculated";auto message=result.message;if(result.bytes)message+=L"\r\n\r\nData processed: "+sizeLabel(result.bytes);if(!result.sha256.empty()&&result.message.find(result.sha256)==std::wstring::npos)message+=L"\r\nSHA-256: "+result.sha256;if(!result.success&&!result.cancelled&&result.error&&result.error!=ERROR_CRC&&result.error!=ERROR_INVALID_DATA&&result.error!=ERROR_GEN_FAILURE)message+=L"\r\nWindows error code: "+std::to_wstring(result.error);report+=L"\r\n\r\n"+headline+L"\r\n"+completed->captureOptions;
   if(result.bytes)report+=L"Data processed: "+sizeLabel(result.bytes)+L"\r\n";
   if(!result.sha256.empty())report+=L"SHA-256: "+result.sha256+L"\r\n";
   if(result.error)report+=L"Windows error code: "+std::to_wstring(result.error)+L"\r\n";if(!result.bad.empty()){report+=L"\r\n\r\nUnreadable byte ranges written as zeros (start - end, exclusive):";for(auto&r:result.bad)report+=L"\r\n  "+std::to_wstring(r.first)+L" - "+std::to_wstring(r.second);message+=L"\r\nSave the report to keep the list of unreadable ranges.";}
  std::wstring saveWarnings,rowSaves;
  if(!jobImage.empty()){
   const auto saved=saveNextToImage(completed->reportFolder,headline,result,completed->captureOptions);
   if(saved.reportError)saveWarnings+=L"\r\n\r\nThe report could not be saved next to the image (Windows error "+
    std::to_wstring(saved.reportError)+L"). Use Save report to keep it.";
   if(!saved.activitySaved)saveWarnings+=L"\r\n\r\nThe activity row could not be saved.";
   if(!saveWarnings.empty()){
    const auto reportOutcome=saved.reportError?L"report save failed (Windows error "+std::to_wstring(saved.reportError)+L")":L"report saved";
    rowSaves=L" ("+reportOutcome+(saved.activitySaved?L", activity saved)":L", activity save failed)");
   }
   completed->reportFolder.close();
  }
  message+=saveWarnings;
  if(batch.empty())report+=saveWarnings;
  lastSha=result.sha256;
  if(!batch.empty()){batchLines+=std::wstring(fingerprintOnly?L"Hashed only ":result.success?L"Intact      ":result.cancelled?L"Cancelled   ":L"Failed      ")+fs::path(batch[batchAt]).filename().wstring()+rowSaves+L"\r\n";(fingerprintOnly?batchHashed:result.success?batchOk:result.cancelled?batchNotRun:batchBad)+=1;
   while(!result.cancelled&&++batchAt<batch.size()){SetWindowTextW(sourceBox,batch[batchAt].c_str());start(w);if(job)return 0; /* the next image of the folder is running */ batchLines+=L"Failed      "+fs::path(batch[batchAt]).filename().wstring()+L" (could not start: "+statusHeadline+L")\r\n";++batchBad;}
   if(result.cancelled)while(++batchAt<batch.size()){batchLines+=L"Not run     "+fs::path(batch[batchAt]).filename().wstring()+L" (batch cancelled)\r\n";++batchNotRun;}
   /* the headline counts what the rows show: hashed-only images were not checked, cancelled ones were not run */
   headline=std::to_wstring(batchOk)+L" intact"+(batchHashed?L", "+std::to_wstring(batchHashed)+L" hashed only (no reference)":std::wstring())+L", "+std::to_wstring(batchBad)+L" failed"+(batchNotRun?L", "+std::to_wstring(batchNotRun)+L" not run":std::wstring());report+=L"\r\n\r\nFolder verification\r\n"+headline+L"\r\n"+report_privacy::redact(batchLines);message=batchLines+L"\r\nLast image:\r\n"+message;if(batchBad){result.success=false;shown.state=2;}batch.clear();lastSha.clear();}
  keepAwake(ES_CONTINUOUS);progress_card::taskbarProgress(w,0,0,result.success?TBPF_NOPROGRESS:TBPF_ERROR);progress_card::flashIfAway(w);
  resultShown=true;busy(w,false);status(result.success?toneGood:result.cancelled?toneWarn:toneBad,headline,message);EnableWindow(GetDlgItem(w,109),TRUE);imageLayout(w);if(closeAfterJob)SendMessageW(w,WM_CLOSE,0,0);}return 0;
 case WM_CLOSE:if(job&&!job->cancel&&!confirmStop(w))return 0;if(hardwareScan){hardwareClosing=true;ShowWindow(w,SW_HIDE);if(job)job->cancel=true;return 0;}if(imageScan){imageScanClose=true;imageScanAgain=false;ShowWindow(w,SW_HIDE);if(job)job->cancel=true;return 0;}if(job){job->cancel=true;closeAfterJob=true;status(toneWarn,L"Cancelling before closing",L"The window closes once the current read or write and cleanup finish.");return 0;}DestroyWindow(w);return 0;case WM_DESTROY:if(hardwareScan){hardwareScan->worker.join();hardwareScan.reset();}hardwareAgain=hardwareHotplug=hardwareClosing=false;speedStop=true;if(speedWorker.joinable())speedWorker.join();if(imageScan){if(imageScan->worker.joinable())imageScan->worker.join();imageScan.reset();}imageScanClose=imageScanAgain=false;progress_card::releaseTaskbar();for(int i=0;i<Operations;++i)if(ownedOperationIcon[i]&&operationIcons[i]){DestroyIcon(operationIcons[i]);operationIcons[i]=nullptr;ownedOperationIcon[i]=false;}ui::cleanup();PostQuitMessage(0);return 0;}
 return DefWindowProcW(w,m,a,b);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){{const auto volume=tool_links::route(tool_links::Kind::Volume);int n=0;auto args=CommandLineToArgvW(GetCommandLineW(),&n);const bool health=volume||(args&&n==2&&!wcscmp(args[1],L"--drive-health"));
 if(args&&n==3&&!wcscmp(args[1],L"--mode"))operation=modeFromName(args[2],operation); // Home's Capture, Verify, Clone and Restore links
 if(args)LocalFree(args);
 if(health){drive_health_ui::collect=[]{std::vector<drive_health::Drive> out;for(auto&d:physical::inventory())out.push_back({L"Disk "+(d.state.number==MAXDWORD?std::wstring(L"?"):std::to_wstring(d.state.number)),d.model,d.serial,d.bus,physical::capacityLabel(d.state.bytes),d.mounts,d.health});return out;};SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);ui::awareness();return drive_health_ui::run(instance,show,static_cast<unsigned>(volume));}} // --drive-health: the read-only Drive Health window
 ui::awareness();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE); /* folder picker */SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&controls);WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=window;c.lpszClassName=L"WaymarkDiskImageClone";c.hCursor=LoadCursor(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);if(!RegisterClassW(&c))return 1;auto w=CreateWindowExW(WS_EX_COMPOSITED,c.lpszClassName,toolTitle,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,1080,900,nullptr,nullptr,instance,nullptr);if(!w)return 1;ui::initialSize(w,1080,900);ShowWindow(w,show);MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(m.message==WM_KEYDOWN&&m.wParam==VK_F5){const int id=mode()==2||(mode()==4&&IsWindowVisible(GetDlgItem(w,131)))?132:102;if(IsWindowEnabled(GetDlgItem(w,id)))SendMessageW(w,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),LPARAM(GetDlgItem(w,id)));continue;}if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return (int)m.wParam;}
