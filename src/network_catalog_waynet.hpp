struct CatalogRun {
 std::thread worker;
 std::mutex lock;
 network_catalog::Cancel cancel{false};
 std::atomic_bool done{false};
 network_catalog::Download progress;
 std::string error;
 std::vector<network_catalog::Row> candidates;
 bool lookup=false,fallback=false;
 ~CatalogRun(){if(worker.joinable())worker.join();}
};
static std::unique_ptr<CatalogRun> catalogRun;
static std::wstring catalogLabel(std::string_view text){return {text.begin(),text.end()};}
static std::wstring packageName(const network_catalog::Row& row){
 auto name=catalogLabel(row.name);
 if(name.size()>4&&(name.substr(name.size()-4)==L"-X64"||name.substr(name.size()-4)==L"-X86"))name.resize(name.size()-4);
 const auto suffix=name.rfind(L'-');
 if(suffix!=name.npos&&home_updates::versionParts(utf8(name.substr(suffix+1))))name.resize(suffix);
 if(name==L"Realtek-RTL8852AE")return L"Realtek Wi-Fi 6 (RTL8852AE)";
 std::replace(name.begin(),name.end(),L'-',L' ');
 return name;
}
static std::wstring mb(std::uint64_t bytes){
 wchar_t size[40];swprintf_s(size,L"%.1f MB",double(bytes)/1000000);return size;
}
static progress_card::Card downloadCard(const network_catalog::Download& state,std::uint64_t now){
 progress_card::Card card;
 card.showPercent=false;
 const bool running=!state.done&&!state.cancelled&&!state.stopped;
 card.title=state.done?(state.failed?L"Done · "+std::to_wstring(state.failed)+L" failed":L"Done"):state.cancelled?L"Download cancelled":state.stopped?L"Download stopped":L"Downloading the offline driver pack";
 card.tone=state.done?(state.failed?progress_card::Warn:progress_card::Good):state.stopped?progress_card::Bad:state.cancelled?progress_card::Warn:progress_card::Info;
 card.indeterminate=state.checking&&running;
 if(state.total){
  card.permille=int((std::min)(state.bytes,state.total)*1000/state.total);
  card.detail=mb(state.bytes)+L" of "+mb(state.total);
  if(running&&state.transferred&&state.started&&now>state.started){
   const auto speed=state.transferred*1000/(now-state.started);
   if(speed){card.detail+=L" · "+mb(speed)+L"/s";
    if(state.bytes<state.total){
     const auto seconds=(state.total-state.bytes)/speed+1;
     card.detail+=seconds>=60?L" · about "+std::to_wstring((seconds+30)/60)+L" min left":L" · about "+std::to_wstring(seconds)+L" sec left";
    }
   }
  }
 }else card.detail=state.checking?L"Checking packages already on the drive":L"";
 card.figures={{L"Verified",std::to_wstring(state.verified),progress_card::Good},
               {L"Already on drive",std::to_wstring(state.reused)},
               {L"Failed",std::to_wstring(state.failed),state.failed?progress_card::Bad:-1}};
 if(!state.current.name.empty()&&!state.done)
  card.steps.push_back({packageName(state.current),L"driver "+catalogLabel(state.current.version)+L" · "+
    std::to_wstring(state.index)+L" of "+std::to_wstring(state.count)+(running&&state.expanding?L" · verifying":L""),
    state.stopped?progress_card::Failed:state.cancelled?progress_card::Skipped:progress_card::Running});
 for(size_t i=0;i<state.failures.size()&&i<3;++i){
  network_catalog::Row failed;failed.name=state.failures[i].name;
  card.steps.push_back({packageName(failed),catalogLabel(state.failures[i].reason),progress_card::Failed});
 }
 if(state.failures.size()>3)card.steps.push_back({L"and "+std::to_wstring(state.failures.size()-3)+L" more failed",L"",progress_card::Failed});
 if(state.done&&state.failed)card.steps.push_back({L"The verified packages are kept",L"Update the driver pack to retry only the failed packages.",progress_card::Skipped});
 return card;
}
static void startCatalog(HWND w,const std::set<std::string>& only={},const Device* device=nullptr){
 if(catalogRun||peSession())return;
 try{
  auto job=std::make_unique<CatalogRun>();
  auto* run=job.get();
  const auto root=runtimeRoot();
  const auto arch=utf8(nativeArch());
  const auto ids=device?device->hardware:std::vector<std::wstring>{};
  run->lookup=device!=nullptr;
  run->worker=std::thread([run,root,arch,ids,only]{
   try{
    const auto entries=network_catalog::loadInventory(root);
    if(entries.empty())throw std::runtime_error("The verified Catalog inventory is unavailable.");
    if(run->lookup){
     OSVERSIONINFOW windows{};windows.dwOSVersionInfoSize=sizeof(windows);
     using Version=LONG(WINAPI*)(OSVERSIONINFOW*);
     const auto getVersion=reinterpret_cast<Version>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
     if(!getVersion||getVersion(&windows))throw std::runtime_error("Could not identify the Windows version.");
     std::set<std::string> models;
     for(auto id:ids){
      for(auto& c:id)c=static_cast<wchar_t>(towupper(c));
      models.insert(utf8(id));
     }
     for(const auto& row:entries){
      if(row.arch!=arch||!row.windows.count(windows.dwBuildNumber>=22000?11:10))continue;
      if(std::any_of(models.begin(),models.end(),[&](const auto& id){return row.models.count(id)!=0;}))
       run->candidates.push_back(row);
     }
     std::stable_sort(run->candidates.begin(),run->candidates.end(),[](const auto& a,const auto& b){
      return home_updates::versionParts(a.version)>home_updates::versionParts(b.version);
     });
    }else run->fallback=network_catalog::build(entries,only,run->cancel,[&](const auto& message){
     std::lock_guard<std::mutex> guard(run->lock);
     run->progress=message;
    });
   }catch(const std::exception& e){run->error=e.what();}
   run->done=true;
  });
  catalogRun=std::move(job);
  downloadState={};
  showDownload=!device;
  SetWindowTextW(downloadLocation,L"");
  if(!device){
   ShowWindow(catalogProgress,SW_SHOWNA);
   ShowWindow(downloadLocation,SW_SHOWNA);
   ShowWindow(cancelButton,SW_SHOWNA);
   EnableWindow(cancelButton,TRUE);
   SetWindowTextW(cancelButton,L"Cancel download");
   SetWindowTextW(catalogProgress,progress_card::summary(downloadCard(downloadState,GetTickCount64())).c_str());
  }else SetWindowTextW(noticeLabel,L"Matching this adapter against the Catalog inventory.");
  // A pack download shows the pack: its progress sits above the full-height package list instead of squeezing the adapters.
  if(!device&&!showPack)openPack(w,true);
  refreshCommands();
  networkLayout(w);
  SetTimer(w,4,125,nullptr);
 }catch(const std::exception&){
  tell(w,TD_WARNING_ICON,L"The Catalog builder did not start",L"Close other WayNet windows and try again.");
 }
}
static const Device* onlineDevice(){
 const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);
 if(peSession()||!inventory.complete||selection<0||size_t(selection)>=rows.size())return nullptr;
 const auto row=rows[size_t(selection)];
 const auto& device=inventory.devices[row.device];
 return row.match<0&&repairable(device.problem)&&!device.hardware.empty()?&device:nullptr;
}
static void searchCatalog(HWND w){
 const auto device=onlineDevice();
 if(!device)return;
 if(!network_catalog::online()){
  const wchar_t* instructions=L"1. Connect a phone with a data-capable USB cable.\n"
     L"2. Turn on mobile data. On Android, enable USB tethering in Hotspot & tethering. "
     L"On iPhone, turn on Personal Hotspot and tap Trust if asked.\n"
     L"3. Wait for Windows to connect, then choose Check connection.";
  if(ui::ask(w,L"WayNet",L"Get online with your phone",instructions,L"",{IDYES,L"Check connection"},L"Cancel")!=IDYES)return;
  if(!network_catalog::online()){
   tell(w,TD_INFORMATION_ICON,L"Windows is still offline",L"Check the USB cable and the phone's connection. Try Find a driver online again.");
   return;
  }
 }
 startCatalog(w,{},device);
}
static void pickCatalogDriver(HWND w,const std::vector<network_catalog::Row>& entries){
 if(entries.empty()){
  tell(w,TD_INFORMATION_ICON,L"No Catalog driver was found",L"The current Catalog inventory has no exact match. Use Add drivers with a signed package from the device maker.");
  return;
 }
 std::vector<std::wstring> labels;
 for(const auto& row:entries){
  if(labels.size()==30)break;
  labels.push_back(catalogLabel(row.name+"\n"+row.version+"  |  "+row.date+"  |  "+std::to_string(row.bytes)+" bytes"));
 }
 std::vector<TASKDIALOG_BUTTON> buttons;
 for(size_t i=0;i<labels.size();++i)buttons.push_back({int(1000+i),labels[i].c_str()});
 TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=w;
 dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_USE_COMMAND_LINKS|TDF_SIZE_TO_CONTENT;
 dialog.dwCommonButtons=TDCBF_CANCEL_BUTTON;dialog.nDefaultButton=IDCANCEL;
 dialog.pszWindowTitle=L"WayNet";dialog.pszMainInstruction=L"Choose a driver to download";
 dialog.pszContent=L"After it downloads, choose Install selected driver to review and confirm installation.";
 dialog.cButtons=static_cast<UINT>(buttons.size());dialog.pButtons=buttons.data();
 const int pick=ui::askConfig(dialog)-1000;
 if(pick>=0&&size_t(pick)<labels.size())startCatalog(w,{entries[size_t(pick)].id});
}
static void pollCatalog(HWND w){
 if(!catalogRun)return;
 const bool done=catalogRun->done.load();
 if(!catalogRun->lookup){
  const auto previousId=downloadState.current.id;
  {
   std::lock_guard<std::mutex> guard(catalogRun->lock);
   downloadState=catalogRun->progress;
  }
  if(done){
   downloadState.cancelled=catalogRun->cancel.load()&&!downloadState.done;
   downloadState.stopped=!downloadState.cancelled&&!catalogRun->error.empty();
  }
  const auto location=downloadState.destination.empty()?L"":(downloadState.portable?L"Saving to the USB: ":L"Saving to this PC: ")+downloadState.destination.wstring();
  SetWindowTextW(downloadLocation,location.c_str());
  if(done&&!downloadState.cancelled&&!catalogRun->error.empty())
   SetWindowTextW(downloadLocation,catalogLabel(catalogRun->error).c_str());
  SetWindowTextW(catalogProgress,progress_card::summary(downloadCard(downloadState,GetTickCount64())).c_str());
  InvalidateRect(catalogProgress,nullptr,FALSE);
  if(previousId!=downloadState.current.id){networkLayout(w);if(showPack)renderPack();}
 }
 if(!done)return;
 auto result=std::move(catalogRun);
 KillTimer(w,4);
 if(closeRequested){if(!scanning)DestroyWindow(w);return;}
 if(showDownload){
  SetWindowTextW(cancelButton,L"Dismiss");EnableWindow(cancelButton,TRUE);
  if(showPack)renderPack();
 }
 refreshCommands();showSelection();
 if(result->lookup){
  if(result->cancel)return;
  if(!result->error.empty())tell(w,TD_WARNING_ICON,L"The Catalog lookup stopped",catalogLabel(result->error));
  else pickCatalogDriver(w,result->candidates);
  return;
 }
 if(scanning)catalogRescan=true;
 else beginScan(w);
}
static void cancelCatalog(){
 if(!catalogRun)return;
 catalogRun->cancel=true;
 EnableWindow(cancelButton,FALSE);
 SetWindowTextW(cancelButton,L"Cancelling...");
}
// The packages that name one of this PC's adapters, for its own architecture: a few MB instead of the full pack.
static std::set<std::string> thisPcPackages(const std::vector<network_catalog::Row>& entries,std::uint64_t& bytes){
 std::set<std::string> ids;bytes=0;
 const auto arch=utf8(nativeArch());
 for(const auto& row:entries)
  if(row.arch==arch&&std::any_of(inventory.devices.begin(),inventory.devices.end(),[&](const auto& d){return matchesAdapter(row,d);})){
   ids.insert(row.id);bytes+=row.bytes;
  }
 return ids;
}
static void confirmPack(HWND w,bool refresh){
 const auto entries=network_catalog::loadInventory(runtimeRoot());
 if(entries.empty()){tell(w,TD_WARNING_ICON,L"Driver pack inventory is unavailable",L"Open WayNet from a complete Waymark runtime.");return;}
 std::uint64_t all=0,mine=0;
 for(const auto& row:entries)all+=row.bytes;
 const auto pc=inventory.complete?thisPcPackages(entries,mine):std::set<std::string>{};
 const auto mineLabel=L"Drivers for this PC\n"+std::to_wstring(pc.size())+(pc.size()==1?L" package":L" packages")+L" for this PC's adapters · up to "+mb(mine);
 const auto allLabel=L"Full pack\nAll "+std::to_wstring(entries.size())+L" packages, for any PC you repair with this USB · up to "+mb(all);
 std::vector<TASKDIALOG_BUTTON> buttons;
 if(!pc.empty())buttons.push_back({1001,mineLabel.c_str()});
 buttons.push_back({1002,allLabel.c_str()});
 TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=w;
 dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_USE_COMMAND_LINKS|TDF_SIZE_TO_CONTENT;
 dialog.dwCommonButtons=TDCBF_CANCEL_BUTTON;dialog.nDefaultButton=buttons.front().nButtonID;
 dialog.pszWindowTitle=L"WayNet";dialog.pszMainInstruction=refresh?L"Update the offline driver pack?":L"Build the offline driver pack?";
 dialog.pszContent=L"Downloads from Microsoft's Update Catalog. Verified packages already on the drive are reused, so an update fetches only what is missing.";
 dialog.cButtons=static_cast<UINT>(buttons.size());dialog.pButtons=buttons.data();
 const int pick=ui::askConfig(dialog);
 if(pick==1001)startCatalog(w,pc);
 else if(pick==1002)startCatalog(w);
}

