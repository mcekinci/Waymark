#include "../../resources/build_version.hpp"
#include "waymark.hpp"
#include <shellapi.h>
#pragma comment(lib,"shell32.lib") // SHFileOperationW: Delete to the Recycle Bin
#include "navigation_model.hpp"
#include "view_layout.hpp"
#include "progress_math.hpp"
#include "settings.hpp"
#include "ui_layout.hpp"
#include "ui_theme.hpp"
#include "shell_integration.hpp"
#include "rename_pattern.hpp"
#include "tools.hpp"
#include "toolkit.hpp"
#include "../../src/progress_card.hpp"
#include "suite_model.hpp"
#include "storage_model.hpp"
#include "computer_location.hpp"
#include "toolbar_icons.hpp"
#include "inspection_filter.hpp"
#include "filesystem_root.hpp"
#include "system_overview.hpp"
#include "listing_worker.hpp"
#include "archive_ui.hpp"
#include <dbt.h>
#include <aclapi.h>
#undef small
#undef min
#undef max
#include "../../src/update_dialog.hpp"
#include <future>

static constexpr UINT ID_FILE_UPDATE=4811;
static constexpr UINT_PTR UpdateTimer=4812;
static std::future<home_updates::Result> fileCheck;
static void CheckFileUpdate(HWND owner){
    if(fileCheck.valid())return;
    if(!SetTimer(owner,UpdateTimer,150,nullptr))return;
    try{
        std::promise<home_updates::Result> pending;
        fileCheck=pending.get_future();
        std::thread([result=std::move(pending)]() mutable {
            try{result.set_value(home_updates::checkWindows(true,updater::peSession()).value_or(home_updates::Result{}));}
            catch(...){result.set_value(home_updates::Result{});}
        }).detach();
    }catch(...){KillTimer(owner,UpdateTimer);fileCheck={};}
}
static void FileUpdateResult(HWND owner){
    if(!fileCheck.valid()||fileCheck.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    KillTimer(owner,UpdateTimer);
    updater::Dialog review;
    review.release=fileCheck.get();
    review.target=updater::currentTarget(updater::peSession(),true);
    if(review.release.state!=home_updates::State::Newer){
        review.release.version.clear();
        if(review.target.reason.empty())review.target.reason=review.release.state==home_updates::State::Current?
            L"WayFile is up to date.":L"WayFile could not check for updates. Try again later.";
    }
    auto notes=home_updates::reviewNotes(review.release.notes);
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,notes.data(),int(notes.size()),nullptr,0);
    review.notes.resize(n);
    if(n)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,notes.data(),int(notes.size()),review.notes.data(),n);
    review.open=[](HWND w,const std::wstring& url){
        auto quoted=L"\""+url+L"\"";
        return reinterpret_cast<INT_PTR>(ShellExecuteW(w,L"open",L"explorer.exe",quoted.c_str(),nullptr,SW_SHOWNORMAL))>32;
    };
    ui::init(owner);
    if(review.show(owner)==IDOK)PostMessageW(owner,WM_CLOSE,0,0);
}

enum {
    ID_COPY_RIGHT=100, ID_COPY_LEFT, ID_PAUSE, ID_CANCEL, ID_VERIFY,
    ID_LOG=106, ID_NEW_FOLDER, ID_RENAME, ID_REFRESH, ID_HELP, ID_TESTS, ID_EXIT, ID_COPY_ACTIVE,
    ID_NEW_TAB, ID_CLOSE_TAB, ID_BACK, ID_FORWARD, ID_ADD_FAVORITE, ID_FAVORITES,
    ID_DETAILS, ID_VIEW, ID_VIEW_STACKED, ID_VIEW_COLUMNS, ID_VIEW_SINGLE, ID_TREES, ID_TRANSFERS, ID_SIZES, ID_FAILURES, ID_RETRY, ID_SAVE_WORKSPACE, ID_SHELL_COPY, ID_SHELL_PASTE, ID_SHELL_OPEN, ID_PROPERTIES, ID_COPY_PATH, ID_COMPUTER, ID_SPLIT_VIEW, ID_CUT, ID_DELETE, ID_LOG_SCALE, ID_SEARCH, ID_STREAMS, ID_PROFILES, ID_SHADOWS, ID_HISTORY, ID_OPEN_TOOLKIT, ID_COMPARE, ID_CHECKSUMS, ID_UNDO_RENAME,
    ID_HOME, ID_PATH0=200, ID_PATH1, ID_GO0, ID_GO1, ID_UP0, ID_UP1, ID_DRIVE0,
    ID_DRIVE1, ID_LIST0, ID_LIST1, ID_BACK0, ID_BACK1, ID_FORWARD0, ID_FORWARD1,
    ID_TABS0, ID_TABS1, ID_FILTER0, ID_FILTER1, ID_PLUS0, ID_PLUS1, ID_TREE0, ID_TREE1,
    ID_RIBBON=300, ID_DUP_TAB, ID_OPEN_TAB, ID_CLOSE_PANE0, ID_CLOSE_PANE1, ID_PRESET, ID_CLEAR_FILTER, ID_TOPMOST, ID_EXPLORER, ID_DISKMGMT, ID_DEVICE_MANAGER, ID_COMMAND_PROMPT, ID_TRANSFER_VIEW, ID_ACCESS, ID_SUPPORT_MENU, ID_SAFE_REMOVE, ID_PASTE_INTO, ID_OPEN_WITH, ID_COMPRESS, ID_DECOMPRESS, ID_MORE_MENU, ID_RESTART_ADMIN,
    ID_BOOKMARK0=500
};
struct FileEntry { wchar_t name[260]; DWORD attributes; ULONGLONG size; ULONGLONG capacity,used; FILETIME modified; wchar_t access[32]; FolderSizeState sizeState; };
struct FolderTab { NavigationHistory<24> history; wchar_t filter[128]; unsigned inspection; };
struct Pane {
    HWND pathEdit, drive, list, go, up, label, summary, back, forward, tabs, filter, plus, close, space, spaceBar, tree, treeLabel;
    wchar_t path[PATH_LIMIT];
    FolderTab folders[12];
    unsigned count, total, tabCount, selectedTab, sortColumn;
    bool descending, syncingTree, unavailable, computer;
    ListingState listingState;
    unsigned treeNodes;
    int sizeHint; // the row the last folder-size result went to; results mostly arrive in row order
    bool capacityKnown;
    LONG sizeGeneration;
    ULONGLONG largestSize;
    bool sizesRunning,sizeIncomplete;
    DWORD storageMask;
};
struct App {
    HINSTANCE instance;
    HWND window, title, subtitle, badge, card, current, summary;
    JobUpdate stats; bool haveStats; int cardTone; // the last transfer figures, shown on the progress card
    wchar_t result[1400]; // the finished transfer's result line; newer status messages show under it
    HWND ribbon, ribbonButtons[24], layoutViews[3], preset; unsigned ribbonPage; bool topmost,hasWaymarkHome;
    HWND supportMenu, tooltip, computer, hoverButton, splitView, copyFiles, cutFiles, pasteFiles, deleteFiles, toolsButton;
    ImportedFiles* pendingDrop;
    bool dropHint;
    wchar_t preDropStatus[1400];
    DWORD cutSequence;
    Job* queued[8]; unsigned queuedCount; // transfers added while one runs; each starts (with its own review) when the one before finishes
    HWND copyRight, copyLeft, pause, cancel, verify, logging, folder, rename, refresh, help, favorites, view, trees, transfers, sizes, failures, retry;
    HFONT font, bold, titleFont, small;
    HBRUSH background, white, tint, stripe;
    HIMAGELIST icons;
    Pane panes[2];
    Job* job;
    FailedItem* failed;
    unsigned active;
    unsigned dpi;
    bool paused, shellDragging, highContrast, logSizes;
    bool showTrees, showTransfers, autoSizes, sizeService, closing, preserveSettings;
    WorkspaceViewState views;
    WorkspaceLayout layout;
    CommandBandGeometry commandBand;
    int split, treeWidths[2], dragging;
    wchar_t lastLog[PATH_LIMIT];
    wchar_t* bookmarks[12];
    unsigned bookmarkCount;
    DWORD driveMask,removedMask,executableDriveMask;
    bool storageDirty,executableStorageLost;
    unsigned storageTicks;
};
static App app={};
static archive_ui::Hooks archiveHooks; // Real archive/Shell IO is installed only by RunApplication.
static bool archiveDialogActive=false;
static std::function<archive_engine::Result(archive_ui::Request&)> archiveDialogFixture;

static std::shared_ptr<DirectoryListing> listingRuns[2];
struct DriveFact {wchar_t root[4];UINT type;bool known=false;ULARGE_INTEGER available{},total{};};
struct DriveRun {std::atomic<bool> cancelled{false},done{false};std::vector<DriveFact> rows;DWORD mask=0;};
static std::shared_ptr<DriveRun> driveRuns[2];
static bool PollDriveListings();
static void CollectDrives(DriveRun& run){try{for(unsigned i=0;i<26&&!run.cancelled;++i)if(run.mask&(1u<<i)){DriveFact f={{static_cast<wchar_t>(L'A'+i),L':',L'\\',0},DRIVE_UNKNOWN};f.type=GetDriveTypeW(f.root);if(f.type==DRIVE_FIXED||f.type==DRIVE_REMOVABLE||f.type==DRIVE_RAMDISK||f.type==DRIVE_CDROM)f.known=GetDiskFreeSpaceExW(f.root,&f.available,&f.total,nullptr)&&f.total.QuadPart;run.rows.push_back(f);}}catch(...){}run.done=true;}

static void CancelListing(unsigned index){if(driveRuns[index])driveRuns[index]->cancelled=true;driveRuns[index].reset();if(listingRuns[index]){listingRuns[index]->cancelled=true;EnableWindow(app.panes[index].list,TRUE);SetWindowTextW(app.panes[index].pathEdit,app.panes[index].path);}listingRuns[index].reset();}
static void PollDirectoryListings();
static bool PollTreeListings();
static void CancelTreeListings();
static void (*transferViewObserver)(bool)=nullptr;
static bool MainOwnsMessage(HWND target,HWND focus){return app.window && GetAncestor(target,GA_ROOT)==app.window && GetAncestor(focus,GA_ROOT)==app.window;}
static FileEntry* GetEntry(Pane& pane,int row);
static void Layout();
static void PlaceStatusRow();
static void RefreshCard();
// The status line. After a transfer the panel shows the card instead, so the card is repainted to show the message.
static void Status(const wchar_t* text) { app.dropHint=false; SetWindowTextW(app.current,text); if (!app.job && app.haveStats) RefreshCard(); }
static void ShowDropFeedback(const wchar_t* destination) {
    if (!destination) {
        if (app.dropHint) Status(app.preDropStatus);
        return;
    }
    wchar_t hint[1400]=L"Release to review copy into: ",current[1400]={};
    lstrcpynW(hint+Length(hint),destination,1300);
    GetWindowTextW(app.current,current,1400);
    if (!app.dropHint) CopyText(app.preDropStatus,1400,current);
    if (!Equal(hint,current)) Status(hint);
    app.dropHint=true;
}
static void ViewText(const wchar_t* title,const wchar_t* text);
static void SyncTree(unsigned index);
static void ResetTreeRoots(Pane& pane);
static void BeginSizeScan(unsigned index,const wchar_t* canonical=nullptr);
static void CancelPaneSizes(unsigned index);
static void UpdateFailureButtons();
static void RestoreWorkspace(SessionLoad (*load)(SavedSession&)=LoadWorkspace);
static bool SaveCurrentWorkspace();
static void UnavailableTab(unsigned index,const wchar_t* path);
static ShellPaths SelectedPaths(unsigned index);
static void ImportFiles(const ShellPaths& files,const wchar_t* destination,bool moving=false,DWORD sequence=0);
static void RunTool(ToolMode mode);
static bool ShowComputer(unsigned index,bool quiet,bool record);
struct RibbonAction { UINT id; const wchar_t* label; unsigned page; ViewRect box; ToolbarIcon icon; };
// The File/Commands/View/Tools/Help commands open from the More (...) button at the end of the ribbon tabs (and Alt or F10), as on Home.
static HMENU commandMenu=nullptr; static HWND moreButton=nullptr;
static const RibbonAction ribbonActions[]={
 {ID_COMPUTER,BandLabels[BandToolkit],0,{0,0,0,0},ToolbarIcon::Computer},
 {ID_NEW_TAB,BandLabels[BandFavorites],0,{0,0,0,0},ToolbarIcon::NewTab},
 {ID_SEARCH,L"Search...",1,{8,48,120,32},ToolbarIcon::Search},
 {ID_CLEAR_FILTER,L"Clear filters",1,{8,84,120,32},ToolbarIcon::Refresh},
 {ID_PROPERTIES,L"Properties",1,{382,48,120,32},ToolbarIcon::Properties},
 {ID_COPY_PATH,L"Copy path",1,{382,84,120,32},ToolbarIcon::Copy},
 {ID_STREAMS,L"Data streams...",1,{526,48,154,32},ToolbarIcon::Log},
 {ID_SHADOWS,L"Shadow copies...",1,{526,84,154,32},ToolbarIcon::History},
 {ID_PROFILES,L"Profile backup...",2,{8,48,154,32},ToolbarIcon::Toolkit},
 {ID_HISTORY,L"Transfer history...",2,{8,84,154,32},ToolbarIcon::History},
 {ID_EXPLORER,L"Explorer",2,{186,48,178,32},ToolbarIcon::Folder},
 {ID_COMMAND_PROMPT,L"Command prompt",2,{186,84,178,32},ToolbarIcon::Computer},
 {ID_DISKMGMT,L"Disk Management",2,{388,48,164,32},ToolbarIcon::Computer},
 {ID_DEVICE_MANAGER,L"Device Manager",2,{388,84,164,32},ToolbarIcon::Settings},
 {ID_COMPARE,L"Compare folders...",2,{576,48,172,32},ToolbarIcon::Compare},
 {ID_CHECKSUMS,L"Checksum list...",2,{576,84,172,32},ToolbarIcon::Checksum},
 {ID_SIZES,L"Folder sizes",3,{8,48,208,32},ToolbarIcon::Sizes},
 {ID_LOG_SCALE,L"Logarithmic bars",3,{8,84,208,32},ToolbarIcon::Sizes},
 {ID_TOPMOST,L"Always on top",3,{240,48,204,32},ToolbarIcon::Computer},
 {ID_SAVE_WORKSPACE,L"Save workspace",3,{468,48,180,32},ToolbarIcon::Log},
 {ID_TRANSFERS,L"Transfer options",3,{468,84,180,32},ToolbarIcon::Transfers}
};
static unsigned Inspection() { const Pane& p=app.panes[app.active]; return p.folders[p.selectedTab].inspection; }

static void UpdateLocationControls() {
    const Pane& active=app.panes[app.active];
    for(unsigned i=0;i<2;++i){EnableWindow(app.panes[i].up,!listingRuns[i]);EnableWindow(app.panes[i].plus,!listingRuns[i]);}
    EnableWindow(GetDlgItem(app.window,ID_NEW_TAB),!listingRuns[app.active]);
    bool folder=!active.computer && !active.unavailable && !listingRuns[app.active], idle=!app.job;
    if(app.preset)EnableWindow(app.preset,folder);
    HWND controls[]={app.copyFiles,app.cutFiles,app.pasteFiles,app.deleteFiles,app.folder,app.rename};
    for (HWND control:controls) EnableWindow(control,idle && folder);
    bool pair=idle && !app.panes[0].computer && !app.panes[1].computer && !app.panes[0].unavailable && !app.panes[1].unavailable && !listingRuns[0] && !listingRuns[1];
    EnableWindow(app.transfers,app.job || CompletedJobCount()!=0);
    EnableWindow(app.copyRight,pair); EnableWindow(app.copyLeft,pair);
    HMENU menu=commandMenu;
    if (menu) {
        const UINT commands[]={ID_SHELL_COPY,ID_CUT,ID_SHELL_PASTE,ID_DELETE,ID_NEW_FOLDER,ID_RENAME,ID_SEARCH,ID_STREAMS};
        for (UINT id:commands) EnableMenuItem(menu,id,MF_BYCOMMAND|(idle && folder ? MF_ENABLED : MF_GRAYED));
        const UINT locations[]={ID_NEW_TAB,ID_DUP_TAB,ID_ADD_FAVORITE};
        for(UINT id:locations)EnableMenuItem(menu,id,MF_BYCOMMAND|(!listingRuns[app.active]?MF_ENABLED:MF_GRAYED));
        const UINT directions[]={ID_COPY_ACTIVE,ID_COPY_RIGHT,ID_COPY_LEFT};
        for (UINT id:directions) EnableMenuItem(menu,id,MF_BYCOMMAND|(pair ? MF_ENABLED : MF_GRAYED));
    }
}
static bool RequireFolder(unsigned index) {
    if (!app.panes[index].computer && !app.panes[index].unavailable && !listingRuns[index]) return true;
    Status(L"Open a connected drive and a folder first. This PC lists drives; it is not a file destination.");
    return false;
}
static COLORREF INK,ACCENT,CANVAS,MUTED,SURFACE,BORDER,TINT,HOVER,STRIPE;
static void ReadColors() {
    HIGHCONTRASTW contrast={}; contrast.cbSize=sizeof(contrast);
    app.highContrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) && (contrast.dwFlags&HCF_HIGHCONTRASTON);
    UiColors colors;
    INK=ColorRef(colors.ink); ACCENT=ColorRef(colors.accent); CANVAS=ColorRef(colors.canvas); MUTED=ColorRef(colors.muted);
    SURFACE=ColorRef(colors.surface); BORDER=ColorRef(colors.line); TINT=ColorRef(colors.tint); HOVER=ColorRef(colors.hover);
    STRIPE=ColorRef(colors.stripe);
    if (app.highContrast) {
        INK=GetSysColor(COLOR_WINDOWTEXT); ACCENT=GetSysColor(COLOR_HIGHLIGHT); CANVAS=SURFACE=STRIPE=GetSysColor(COLOR_WINDOW);
        MUTED=INK; BORDER=GetSysColor(COLOR_WINDOWTEXT); TINT=HOVER=SURFACE;
    }
}
static void Theme(HWND control,const wchar_t* name,const wchar_t* list) {
    wchar_t directory[MAX_PATH+1]={}; UINT n=GetSystemDirectoryW(directory,MAX_PATH+1);
    auto path=n && n<=MAX_PATH ? Join(directory,L"uxtheme.dll") : nullptr;
    HMODULE module=path ? LoadLibraryW(path) : nullptr; Release(path);
    if (module) {
        using ThemeFunction=HRESULT(WINAPI*)(HWND,LPCWSTR,LPCWSTR);
        auto theme=reinterpret_cast<ThemeFunction>(reinterpret_cast<ULONG_PTR>(GetProcAddress(module,"SetWindowTheme")));
        if (theme) theme(control,name,list);
        FreeLibrary(module);
    }
}
static void ColorProgress(HWND control) {
    if (!control) return;
    Theme(control,app.highContrast ? nullptr : L"",app.highContrast ? nullptr : L"");
    SendMessageW(control,PBM_SETBKCOLOR,0,static_cast<LPARAM>(BORDER));
    SendMessageW(control,PBM_SETBARCOLOR,0,static_cast<LPARAM>(ACCENT));
}
static int Scale(int value) { return MulDiv(value,static_cast<int>(app.dpi),96); }
static void Place(HWND w,int x,int y,int width,int height) {
    RECT now; GetWindowRect(w,&now); MapWindowPoints(nullptr,GetParent(w),reinterpret_cast<POINT*>(&now),2);
    int px=Scale(x),py=Scale(y),pw=Scale(width>0 ? width : 0),ph=Scale(height>0 ? height : 0);
    if (now.left==px && now.top==py && now.right-now.left==pw && now.bottom-now.top==ph) return; // unchanged: no repaint
    SetWindowPos(w,nullptr,px,py,pw,ph,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
}
static void SetFont(HWND w,HFONT font=nullptr) { SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(font ? font : app.font),TRUE); }
static HWND Control(const wchar_t* type,const wchar_t* text,DWORD style,int id) {
    HWND h=CreateWindowExW(0,type,text,WS_CHILD|WS_VISIBLE|style,0,0,1,1,app.window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),app.instance,nullptr);
    SetFont(h); return h;
}
static LRESULT CALLBACK AddressDisplay(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    // Shorten only what is painted. The edit keeps the full path and its native editing behavior.
    if (GetFocus()!=h && (message==WM_PAINT || message==WM_PRINTCLIENT)) {
        PAINTSTRUCT paint={};
        HDC dc=message==WM_PAINT ? BeginPaint(h,&paint) : reinterpret_cast<HDC>(w);
        RECT bounds={}; GetClientRect(h,&bounds);
        FillRect(dc,&bounds,app.white);
        wchar_t path[PATH_LIMIT];
        const int length=GetWindowTextW(h,path,PATH_LIMIT);
        auto font=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0)));
        SetBkMode(dc,TRANSPARENT); SetTextColor(dc,INK);
        DrawTextW(dc,path,length,&bounds,DT_PATH_ELLIPSIS|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER);
        SelectObject(dc,font);
        if (message==WM_PAINT) EndPaint(h,&paint);
        return 0;
    }
    if (message==WM_NCDESTROY) RemoveWindowSubclass(h,AddressDisplay,id);
    const LRESULT result=DefSubclassProc(h,message,w,l);
    if (message==WM_SETFOCUS || message==WM_KILLFOCUS || message==WM_SETTEXT || message==WM_SIZE)
        InvalidateRect(h,nullptr,FALSE);
    return result;
}
static LRESULT CALLBACK ButtonFeedback(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (message==WM_MOUSEMOVE && app.hoverButton!=h) {
        HWND old=app.hoverButton; app.hoverButton=h; if (old) InvalidateRect(old,nullptr,FALSE); InvalidateRect(h,nullptr,FALSE);
        TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,h,0}; TrackMouseEvent(&track);
    } else if (message==WM_MOUSELEAVE && app.hoverButton==h) { app.hoverButton=nullptr; InvalidateRect(h,nullptr,FALSE); }
    else if (message==WM_NCDESTROY) { if (app.hoverButton==h) app.hoverButton=nullptr; RemoveWindowSubclass(h,ButtonFeedback,id); }
    return DefSubclassProc(h,message,w,l);
}
static HWND Button(const wchar_t* text,int id) {
    HWND button=Control(L"BUTTON",text,WS_TABSTOP|BS_OWNERDRAW,id);
    if (button) SetWindowSubclass(button,ButtonFeedback,static_cast<UINT_PTR>(id),0);
    return button;
}
static void Hint(HWND control,const wchar_t* text) {
    if (!app.tooltip || !control) return;
    TOOLINFOW info={}; info.cbSize=sizeof(info); info.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
    info.hwnd=app.window; info.uId=reinterpret_cast<UINT_PTR>(control); info.lpszText=const_cast<wchar_t*>(text);
    SendMessageW(app.tooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&info));
}
static void Alert(const wchar_t* heading,DWORD error) {
    wchar_t text[1600]={}, message[1024]={};
    if (error) ErrorText(error,message,1024); // error 0 means nothing failed at the OS level: no "completed successfully" line
    CopyText(text,1600,heading);
    if (message[0] && Length(text)+Length(message)+5<1600) { lstrcatW(text,L"\r\n\r\n"); lstrcatW(text,message); }
    if ((error==ERROR_ACCESS_DENIED || error==ERROR_PRIVILEGE_NOT_HELD) && Length(text)<1530)
        lstrcatW(text,L"\r\n\r\nMore > Commands > Restart as administrator");
    UiAsk(app.window,text,L"Action not completed",MB_OK|MB_ICONWARNING);
}
static void ResetEntries(Pane& p) {
    int count=ListView_GetItemCount(p.list);
    for (int i=0;i<count;++i) {
        LVITEMW item={}; item.mask=LVIF_PARAM; item.iItem=i;
        if (ListView_GetItem(p.list,&item)) Release(reinterpret_cast<void*>(item.lParam));
    }
    ListView_DeleteAllItems(p.list);ListView_EnableGroupView(p.list,FALSE);ListView_RemoveAllGroups(p.list); p.count=0;
}
static void GroupFolderItems(Pane& p){
    unsigned counts[2]={};
    for(int row=0;row<ListView_GetItemCount(p.list);++row){auto entry=GetEntry(p,row);if(entry)++counts[(entry->attributes&FILE_ATTRIBUTE_DIRECTORY)?0:1];}
    const wchar_t* names[]={L"Directories",L"Files"};
    for(int n=0;n<2;++n)if(counts[n]){LVGROUP group={};group.cbSize=sizeof(group);group.mask=LVGF_HEADER|LVGF_GROUPID;group.pszHeader=const_cast<wchar_t*>(names[n]);group.iGroupId=n+1;ListView_InsertGroup(p.list,-1,&group);}
    ListView_EnableGroupView(p.list,TRUE);
    for(int row=0;row<ListView_GetItemCount(p.list);++row){auto entry=GetEntry(p,row);if(!entry)continue;LVITEMW item={};item.mask=LVIF_GROUPID;item.iItem=row;item.iGroupId=(entry->attributes&FILE_ATTRIBUTE_DIRECTORY)?1:2;ListView_SetItem(p.list,&item);}
    LVGROUPMETRICS metrics={};metrics.cbSize=sizeof(metrics);metrics.mask=LVGMF_BORDERSIZE;metrics.Top=Scale(6);metrics.Bottom=Scale(10);ListView_SetGroupMetrics(p.list,&metrics);
}
static int CALLBACK SortEntries(LPARAM a,LPARAM b,LPARAM parameter) {
    auto x=reinterpret_cast<FileEntry*>(a), y=reinterpret_cast<FileEntry*>(b);
    auto pane=reinterpret_cast<Pane*>(parameter);
    bool xd=(x->attributes&FILE_ATTRIBUTE_DIRECTORY)!=0,yd=(y->attributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
    if (xd!=yd) return xd ? -1 : 1;
    int result=0;
    if(pane->computer && pane->sortColumn>=1 && pane->sortColumn<=3){
        bool knownX=x->sizeState==FolderSizeState::Complete,knownY=y->sizeState==FolderSizeState::Complete;
        if(knownX!=knownY)return knownX?-1:1;
        long double vx=pane->sortColumn==1?x->capacity:pane->sortColumn==3?x->capacity-x->used:x->capacity?static_cast<long double>(x->used)/x->capacity:0;
        long double vy=pane->sortColumn==1?y->capacity:pane->sortColumn==3?y->capacity-y->used:y->capacity?static_cast<long double>(y->used)/y->capacity:0;
        result=vx<vy?-1:vx>vy?1:0;
    }
    else if (pane->sortColumn==1) result=x->size<y->size ? -1 : x->size>y->size ? 1 : 0;
    else if (pane->sortColumn==3) result=CompareFileTime(&x->modified,&y->modified);
    if (!result) result=CompareStringOrdinal(x->name,-1,y->name,-1,TRUE)-CSTR_EQUAL;
    return pane->descending ? -result : result;
}
// The header shows which column sorts the list and in which direction, as Explorer does.
static void ShowSortArrow(const Pane& p) {
    HWND header=ListView_GetHeader(p.list);
    for (int c=0;c<Header_GetItemCount(header);++c) {
        HDITEMW item={}; item.mask=HDI_FORMAT; if (!Header_GetItem(header,c,&item)) continue;
        item.fmt&=~(HDF_SORTUP|HDF_SORTDOWN);
        if (static_cast<unsigned>(c)==p.sortColumn) item.fmt|=p.descending ? HDF_SORTDOWN : HDF_SORTUP;
        Header_SetItem(header,c,&item);
    }
}
static void UpdatePaneSummary(Pane& p) {
    if((&p==&app.panes[0]&&listingRuns[0])||(&p==&app.panes[1]&&listingRuns[1])){SetWindowTextW(p.summary,L"Loading folder... Previous rows are temporarily disabled.");return;}
    if (p.unavailable) { SetWindowTextW(p.summary,L"Storage unavailable - reconnect, then choose Go or another folder"); return; }
    if (p.computer) {
        wchar_t text[160]; wsprintfW(text,L"%u connected %s  \x00B7  double-click a drive to browse",p.count,p.count==1?L"drive":L"drives");
        if(p.listingState!=ListingState::Complete)wsprintfW(text,L"%u %s shown  \x00B7  incomplete listing; refresh required",p.count,p.count==1?L"drive":L"drives");
        else if(p.count!=p.total)wsprintfW(text,L"%u of %u %s shown  \x00B7  filter active",p.count,p.total,p.total==1?L"drive":L"drives");
        SetWindowTextW(p.summary,text); return;
    }
    wchar_t number[32], text[512]={}; Number(number,32,p.count);
    CopyText(text,512,number); lstrcatW(text,p.listingState==ListingState::Complete?L" items":L" items shown  \x00B7  incomplete listing; total unknown");
    if (p.listingState==ListingState::Complete && p.count!=p.total) { lstrcatW(text,L" of "); Number(number,32,p.total); lstrcatW(text,number); lstrcatW(text,L" in folder"); }
    if(p.listingState==ListingState::RowLimit)lstrcatW(text,L"  \x00B7  row limit reached");
    else if(p.listingState==ListingState::AllocationFailure)lstrcatW(text,L"  \x00B7  memory limit");
    else if(p.listingState==ListingState::EnumerationError)lstrcatW(text,L"  \x00B7  read error; refresh required");
    int selected=static_cast<int>(ListView_GetSelectedCount(p.list));
    if (selected) { lstrcatW(text,L"  \x00B7  "); Number(number,32,static_cast<ULONGLONG>(selected)); lstrcatW(text,number); lstrcatW(text,L" selected"); }
    if (p.sizesRunning) lstrcatW(text,L"  \x00B7  scanning sizes");
    else if (p.sizeIncomplete) lstrcatW(text,L"  \x00B7  some sizes incomplete");
    SetWindowTextW(p.summary,text);
}
static void SetActivePane(unsigned index) {
    app.active=index;
    UpdateLocationControls();
    SetWindowTextW(app.panes[0].label,L"A");
    SetWindowTextW(app.panes[1].label,L"B");
    if(app.preset) SendMessageW(app.preset,CB_SETCURSEL,Inspection(),0);
    PlaceStatusRow();
    if (app.window) { InvalidateRect(app.window,nullptr,FALSE); if (app.copyRight) InvalidateRect(app.copyRight,nullptr,FALSE); if (app.copyLeft) InvalidateRect(app.copyLeft,nullptr,FALSE); }
}
static void UpdateTabs(Pane& p) {
    while(TabCtrl_GetItemCount(p.tabs)>static_cast<int>(p.tabCount))TabCtrl_DeleteItem(p.tabs,TabCtrl_GetItemCount(p.tabs)-1);
    for (unsigned i=0;i<p.tabCount;++i) {
        const wchar_t* path=p.folders[i].history.Current();
        wchar_t title[80]={};
        if (path) {
            unsigned length=Length(path);
            while (length>3 && path[length-1]==L'\\') --length;
            unsigned start=length; while (start && path[start-1]!=L'\\') --start;
            if (!start || start==length) lstrcpynW(title,path,80);
            else lstrcpynW(title,path+start,static_cast<int>((length-start<75 ? length-start : 75)+1));
        } else CopyText(title,80,L"Folder");
        TCITEMW tab={}; tab.mask=TCIF_TEXT; tab.pszText=title;
        if(i>=static_cast<unsigned>(TabCtrl_GetItemCount(p.tabs)))TabCtrl_InsertItem(p.tabs,static_cast<int>(i),&tab);
        else {wchar_t previous[80]={};TCITEMW old={};old.mask=TCIF_TEXT;old.pszText=previous;old.cchTextMax=80;TabCtrl_GetItem(p.tabs,i,&old);if(CompareStringOrdinal(previous,-1,title,-1,FALSE)!=CSTR_EQUAL)TabCtrl_SetItem(p.tabs,i,&tab);}
    }
    TabCtrl_SetCurSel(p.tabs,static_cast<int>(p.selectedTab));
    EnableWindow(p.back,p.folders[p.selectedTab].history.Target(-1)!=nullptr);
    EnableWindow(p.forward,p.folders[p.selectedTab].history.Target(1)!=nullptr);
    EnableWindow(p.close,p.tabCount>1);
}
static bool MatchesFilter(const wchar_t* name,const wchar_t* filter) {
    unsigned n=Length(filter),m=Length(name);
    if (!n) return true;
    if (n>m) return false;
    for (unsigned i=0;i+n<=m;++i)
        if (CompareStringOrdinal(name+i,static_cast<int>(n),filter,static_cast<int>(n),TRUE)==CSTR_EQUAL) return true;
    return false;
}
static void UpdateSpace(Pane& p,const DirectoryListing* snapshot=nullptr) {
    p.capacityKnown=false;ShowWindow(p.spaceBar,SW_HIDE);
    if (p.unavailable) { SetWindowTextW(p.space,L"Storage unavailable"); return; }
    if (p.computer) { SetWindowTextW(p.space,L""); return; } // This PC lists each drive's usage in its rows
    ULARGE_INTEGER available={},total={},free={}; wchar_t a[48],b[48],text[192]={};
    if (snapshot && snapshot->capacityKnown) {
        available=snapshot->available;total=snapshot->capacity;
        ULONGLONG occupied=total.QuadPart-(available.QuadPart>total.QuadPart ? total.QuadPart : available.QuadPart);
        p.capacityKnown=true;unsigned percent=RatioPixels(occupied,total.QuadPart,100);
        SizeText(a,48,available.QuadPart); SizeText(b,48,total.QuadPart);
        wsprintfW(text,L"%u%% used  /  %s available of %s",percent,a,b);
        SendMessageW(p.spaceBar,PBM_SETPOS,percent,0);
        SendMessageW(p.spaceBar,PBM_SETBARCOLOR,0,percent>=90 && !app.highContrast ? ColorRef(UiColors().danger) : ACCENT);
        ShowWindow(p.spaceBar,SW_SHOWNA);
    } else CopyText(text,192,L"Storage usage unavailable");
    SetWindowTextW(p.space,text);
}
// Resolve canonical GUID task paths before the worker starts and the medium is lost.
static DWORD StorageMaskForPath(const wchar_t* path) {
    DWORD mask=PathDriveMask(path);
    if (mask || !path || Length(path)<12 || CompareStringOrdinal(path,11,L"\\\\?\\Volume{",11,TRUE)!=CSTR_EQUAL) return mask;
    unsigned end=11; while (end<62 && path[end] && path[end]!=L'}') ++end;
    if (path[end]!=L'}' || path[end+1]!=L'\\') return 0;
    wchar_t volume[65]={},mounts[2048]={};
    for (unsigned i=0;i<end+2;++i) volume[i]=path[i];
    DWORD needed=0;
    if (GetVolumePathNamesForVolumeNameW(volume,mounts,2048,&needed)) {
        for (unsigned at=0;at<2048 && mounts[at];) {
            mask|=PathDriveMask(mounts+at);
            while (at<2048 && mounts[at]) ++at;
            ++at;
        }
    }
    return mask;
}
static bool ApplyListing(unsigned index,const DirectoryListing& snapshot){
    Pane& p=app.panes[index];bool quiet=snapshot.quiet,record=snapshot.record;
    EnableWindow(p.list,TRUE);
    if(snapshot.error){
        // A selected/restored tab belongs to the requested location, not the old
        // pane contents. A failed ordinary Go/Back/Forward keeps its old location.
        if(!record&&!snapshot.historyDirection)UnavailableTab(index,snapshot.path.c_str());
        else {SetWindowTextW(p.pathEdit,p.path);SetWindowTextW(p.summary,L"Folder could not be opened / previous location retained");UpdateTabs(p);UpdateLocationControls();}
        if(!quiet)Alert(L"The folder could not be opened.",snapshot.error);return false;
    }
    CancelPaneSizes(index); p.largestSize=0; p.sizeIncomplete=false; p.unavailable=false; p.computer=false; p.storageMask=snapshot.storageMask;
    SendMessageW(p.list,WM_SETREDRAW,FALSE,0); ResetEntries(p);
    CopyText(p.path,PATH_LIMIT,snapshot.path.c_str()); SetWindowTextW(p.pathEdit,snapshot.path.c_str());
    if(snapshot.historyDirection)p.folders[p.selectedTab].history.Move(snapshot.historyDirection);
    if ((record || !p.folders[p.selectedTab].history.count) && !p.folders[p.selectedTab].history.Push(snapshot.path.c_str()) && !quiet) Alert(L"Folder opened, but navigation history could not be updated.",ERROR_NOT_ENOUGH_MEMORY);
    p.total=snapshot.total;p.listingState=snapshot.state;
    bool allocationFailed=false;
    for(const auto& data:snapshot.rows){
            auto entry=static_cast<FileEntry*>(Allocate(sizeof(FileEntry)));
            if (!entry) { allocationFailed=true; break; }
            CopyText(entry->name,260,data.cFileName); entry->attributes=data.dwFileAttributes;
            entry->size=(static_cast<ULONGLONG>(data.nFileSizeHigh)<<32)|data.nFileSizeLow; entry->modified=data.ftLastWriteTime;
            entry->sizeState=(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ? FolderSizeState::NotScanned : FolderSizeState::Complete;
            if (!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && entry->size>p.largestSize) p.largestSize=entry->size;
            LVITEMW item={}; item.mask=LVIF_TEXT|LVIF_PARAM|LVIF_IMAGE; item.iItem=static_cast<int>(p.count);
            item.pszText=entry->name; item.lParam=reinterpret_cast<LPARAM>(entry); item.iImage=(entry->attributes&FILE_ATTRIBUTE_DIRECTORY) ? 0 : 1;
            int row=ListView_InsertItem(p.list,&item);
            if (row<0) { Release(entry); allocationFailed=true; break; }
            wchar_t size[48]={},date[80]={},time[48]={};
            if (!(entry->attributes&FILE_ATTRIBUTE_DIRECTORY)) SizeText(size,48,entry->size);
            FILETIME local={}; SYSTEMTIME st={};
            if (FileTimeToLocalFileTime(&entry->modified,&local) && FileTimeToSystemTime(&local,&st)) {
                GetDateFormatW(LOCALE_USER_DEFAULT,DATE_SHORTDATE,&st,nullptr,date,80);
                GetTimeFormatW(LOCALE_USER_DEFAULT,TIME_NOSECONDS,&st,nullptr,time,48);
                if (Length(date)+Length(time)+2<80) { lstrcatW(date,L" "); lstrcatW(date,time); }
            }
            const wchar_t* type=(entry->attributes&FILE_ATTRIBUTE_REPARSE_POINT) ? L"Link (skipped)" :
                (entry->attributes&FILE_ATTRIBUTE_ENCRYPTED) ? L"Encrypted (skipped)" :
                (entry->attributes&FILE_ATTRIBUTE_DIRECTORY) ? L"Folder" : L"File";
            ListView_SetItemText(p.list,row,1,size); ListView_SetItemText(p.list,row,3,date);
            ListView_SetItemText(p.list,row,4,const_cast<wchar_t*>(type));
            ListView_SetItemText(p.list,row,5,const_cast<wchar_t*>(entry->attributes&FILE_ATTRIBUTE_HIDDEN?L"H":L""));
            ListView_SetItemText(p.list,row,6,const_cast<wchar_t*>(entry->attributes&FILE_ATTRIBUTE_READONLY?L"R":L""));
            ListView_SetItemText(p.list,row,7,const_cast<wchar_t*>(entry->attributes&FILE_ATTRIBUTE_SYSTEM?L"S":L""));
            ListView_SetItemText(p.list,row,8,const_cast<wchar_t*>(L"Not checked")); ++p.count;
    }
    if(allocationFailed)p.listingState=ListingState::AllocationFailure;
    GroupFolderItems(p);
    ListView_SortItems(p.list,SortEntries,reinterpret_cast<LPARAM>(&p)); SendMessageW(p.list,WM_SETREDRAW,TRUE,0); InvalidateRect(p.list,nullptr,TRUE);
    if (p.path[0] && p.path[1]==L':') {
        int count=static_cast<int>(SendMessageW(p.drive,CB_GETCOUNT,0,0));
        for (int i=0;i<count;++i) {
            wchar_t label[128]={}; SendMessageW(p.drive,CB_GETLBTEXT,static_cast<WPARAM>(i),reinterpret_cast<LPARAM>(label));
            if (label[0]==p.path[0]) SendMessageW(p.drive,CB_SETCURSEL,static_cast<WPARAM>(i),0);
        }
    } else SendMessageW(p.drive,CB_SETCURSEL,static_cast<WPARAM>(-1),0);
    UpdatePaneSummary(p); UpdateTabs(p); UpdateSpace(p,&snapshot);
    if (app.showTrees) SyncTree(index);
    if (app.autoSizes && !app.job) BeginSizeScan(index,snapshot.canonical.c_str());
    UpdateLocationControls();
    if (app.window) Layout();
    return true;
}
static bool Navigate(unsigned index,const wchar_t* requested,bool quiet=false,bool record=true,int historyDirection=0){
    CancelListing(index);EnableWindow(app.panes[index].list,TRUE);
    if(IsComputerLocation(requested)){bool opened=ShowComputer(index,quiet,record);if(opened&&historyDirection){app.panes[index].folders[app.panes[index].selectedTab].history.Move(historyDirection);UpdateTabs(app.panes[index]);}return opened;}
    wchar_t full[PATH_LIMIT];DWORD n=GetFullPathNameW(requested,PATH_LIMIT,full,nullptr);if(!n||n>=PATH_LIMIT){UpdatePaneSummary(app.panes[index]);return false;}
    try{auto pending=std::make_shared<DirectoryListing>();pending->path=full;pending->filter=app.panes[index].folders[app.panes[index].selectedTab].filter;pending->inspection=app.panes[index].folders[app.panes[index].selectedTab].inspection;pending->quiet=quiet;pending->record=record;pending->historyDirection=historyDirection;
        // Capture mount dependencies before a removal can make a GUID path's
        // drive-letter mapping unavailable. The worker never mutates this field.
        pending->storageMask=StorageMaskForPath(pending->path.c_str());
        if(!app.window){CollectDirectory(*pending);return ApplyListing(index,*pending);} // Disposable native fixture host.
        std::thread([pending]{CollectDirectory(*pending);}).detach();listingRuns[index]=pending;
        CancelPaneSizes(index);EnableWindow(app.panes[index].list,FALSE);SetWindowTextW(app.panes[index].pathEdit,full);SetWindowTextW(app.panes[index].summary,L"Loading folder... Previous rows are temporarily disabled.");UpdateLocationControls();SetTimer(app.window,6,80,nullptr);return true;
    }catch(const std::exception& error){wchar_t reason[512]{};MultiByteToWideChar(CP_UTF8,0,error.what(),-1,reason,512);ReportSelfTestDetail(reason);ReportSelfTestDetail(L"\r\n");if(!quiet)Alert(L"The folder worker could not start.",ERROR_NOT_ENOUGH_MEMORY);return false;}
}
static void PollDirectoryListings(){
    bool active=false;for(unsigned i=0;i<2;++i){auto pending=listingRuns[i];if(!pending)continue;if(!pending->done.load()){active=true;continue;}listingRuns[i].reset();if(!pending->cancelled && !app.closing)ApplyListing(i,*pending);}
    bool driveActive=PollDriveListings(),treeActive=PollTreeListings();if(!active && !treeActive && !driveActive)KillTimer(app.window,6);
}
static const wchar_t* DriveDescription(UINT type) {
    if (type==DRIVE_FIXED) return L"Local disk";
    if (type==DRIVE_REMOVABLE) return L"Removable drive";
    if (type==DRIVE_REMOTE) return L"Network drive";
    if (type==DRIVE_CDROM) return L"Optical drive";
    if (type==DRIVE_RAMDISK) return L"RAM disk";
    return L"Drive";
}
static bool PollDriveListings(){
 bool active=false;
 for(unsigned i=0;i<2;++i){auto run=driveRuns[i];if(!run)continue;if(!run->done.load()){active=true;continue;}driveRuns[i].reset();Pane& p=app.panes[i];if(!p.computer||run->cancelled)continue;
  for(int row=ListView_GetItemCount(p.list)-1;row>=0;--row){auto entry=GetEntry(p,row);if(!entry)continue;ListView_SetItemText(p.list,row,2,const_cast<wchar_t*>(L"Unavailable"));for(const auto& fact:run->rows)if(Equal(entry->name,fact.root)){
   const wchar_t* kind=DriveDescription(fact.type);wchar_t label[80];wsprintfW(label,L"%s (%c:)",kind,fact.root[0]);ListView_SetItemText(p.list,row,0,label);ListView_SetItemText(p.list,row,4,const_cast<wchar_t*>(kind));
   if(!MatchesFilter(label,p.folders[p.selectedTab].filter)){--p.count;ListView_DeleteItem(p.list,row);Release(entry);break;}
   if(fact.known){entry->capacity=fact.total.QuadPart;entry->used=entry->capacity-(fact.available.QuadPart>entry->capacity?entry->capacity:fact.available.QuadPart);entry->sizeState=FolderSizeState::Complete;wchar_t capacity[48],available[48],usage[48];SizeText(capacity,48,entry->capacity);SizeText(available,48,fact.available.QuadPart);wsprintfW(usage,L"%u%% used",RatioPixels(entry->used,entry->capacity,100));ListView_SetItemText(p.list,row,1,capacity);ListView_SetItemText(p.list,row,2,usage);ListView_SetItemText(p.list,row,3,available);}
   else ListView_SetItemText(p.list,row,2,const_cast<wchar_t*>(fact.type==DRIVE_CDROM?L"No disc":L"Unavailable"));
  }}ListView_SortItems(p.list,SortEntries,reinterpret_cast<LPARAM>(&p));UpdatePaneSummary(p);InvalidateRect(p.list,nullptr,TRUE);
 }return active;
}
static bool ShowComputer(unsigned index,bool quiet,bool record) {
    CancelListing(index);Pane& p=app.panes[index];
    CancelPaneSizes(index); ResetEntries(p);
    p.computer=true; p.unavailable=false; p.storageMask=0; p.total=0; p.largestSize=0; p.sizeIncomplete=false;p.listingState=ListingState::Complete;
    CopyText(p.path,PATH_LIMIT,ComputerLocation); SetWindowTextW(p.pathEdit,ComputerLocation);
    if ((record || !p.folders[p.selectedTab].history.count) && !p.folders[p.selectedTab].history.Push(ComputerLocation) && !quiet)
        Alert(L"This PC opened, but navigation history could not be updated.",ERROR_NOT_ENOUGH_MEMORY);
    DWORD mask=GetLogicalDrives()&~app.removedMask; bool complete=true;
    SendMessageW(p.list,WM_SETREDRAW,FALSE,0);
    for (unsigned i=0;i<26;++i) if (mask&(1u<<i)) {
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0};
        ++p.total;
        const wchar_t* kind=L"Drive";
        wchar_t label[80]; wsprintfW(label,L"%s (%c:)",kind,root[0]);
        auto entry=static_cast<FileEntry*>(Allocate(sizeof(FileEntry)));
        if (!entry) { complete=false; break; }
        CopyText(entry->name,260,root); entry->attributes=FILE_ATTRIBUTE_DIRECTORY; entry->sizeState=FolderSizeState::NotScanned;
        LVITEMW item={}; item.mask=LVIF_TEXT|LVIF_PARAM|LVIF_IMAGE; item.iItem=static_cast<int>(p.count);
        item.pszText=label; item.lParam=reinterpret_cast<LPARAM>(entry); item.iImage=2;
        int row=ListView_InsertItem(p.list,&item);
        if (row<0) { Release(entry); complete=false; break; }
        ListView_SetItemText(p.list,row,2,const_cast<wchar_t*>(L"Checking..."));
        ListView_SetItemText(p.list,row,4,const_cast<wchar_t*>(kind));
        ++p.count;
    }
    SendMessageW(p.drive,CB_SETCURSEL,static_cast<WPARAM>(-1),0);
    if(!complete)p.listingState=ListingState::AllocationFailure;
    UpdateTabs(p); UpdatePaneSummary(p); UpdateSpace(p); UpdateLocationControls();
    try{auto pending=std::make_shared<DriveRun>();pending->mask=mask;driveRuns[index]=pending;if(app.window){std::thread([pending]{CollectDrives(*pending);}).detach();SetTimer(app.window,6,80,nullptr);}else{CollectDrives(*pending);PollDriveListings();}}
    catch(...){driveRuns[index].reset();SetWindowTextW(p.summary,L"Drive capacity collection could not start. Refresh to try again.");}

    if (app.showTrees) SyncTree(index);
    if (!complete) SetWindowTextW(p.summary,L"Drive listing incomplete: not enough memory. Refresh to try again.");
    SendMessageW(p.list,WM_SETREDRAW,TRUE,0); InvalidateRect(p.list,nullptr,TRUE);
    if (app.window) Layout();
    return true;
}
static void ReloadDrives(Pane& p,bool resetTree=true) {
    SendMessageW(p.drive,CB_RESETCONTENT,0,0); DWORD mask=GetLogicalDrives()&~app.removedMask;
    for (unsigned i=0;i<26;++i) if (mask&(1u<<i)) {
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0},label[128]={};
        UINT type=GetDriveTypeW(root); const wchar_t* description=L"Drive";
        if (type==DRIVE_FIXED) description=L"Local disk";
        else if (type==DRIVE_REMOVABLE) description=L"Removable";
        else if (type==DRIVE_REMOTE) description=L"Network";
        else if (type==DRIVE_CDROM) description=L"Optical";
        else if (type==DRIVE_RAMDISK) description=L"RAM disk";
        // Do not open media to fetch volume labels during automatic refresh.
        wsprintfW(label,L"%c:  %s",root[0],description);
        LRESULT row=SendMessageW(p.drive,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
        if (row>=0 && (PathDriveMask(p.path)&(1u<<i))) SendMessageW(p.drive,CB_SETCURSEL,static_cast<WPARAM>(row),0);
    }
    if (resetTree) ResetTreeRoots(p);
}
// The tree owns one path per real node. Placeholder nodes have no payload.
struct TreeFolder { wchar_t* path; bool loaded; LONG serial; };
struct TreeRun {std::shared_ptr<DirectoryListing> listing;unsigned pane;HTREEITEM node;LONG serial;};
static std::vector<TreeRun> treeRuns;static volatile LONG treeSerial=0;
static TreeFolder* TreeData(Pane& p,HTREEITEM node) {
    TVITEMW item={}; item.mask=TVIF_PARAM; item.hItem=node;
    return TreeView_GetItem(p.tree,&item) ? reinterpret_cast<TreeFolder*>(item.lParam) : nullptr;
}
static void CancelTreeListings(){
    for(auto& run:treeRuns){
        run.listing->cancelled=true;
        Pane& p=app.panes[run.pane];auto node=TreeData(p,run.node);
        if(!node||node->serial!=run.serial)continue;
        node->loaded=false;
        // A surviving node must be expandable again after its worker is canceled.
        HTREEITEM placeholder=TreeView_GetChild(p.tree,run.node);
        if(placeholder&&!TreeData(p,placeholder))TreeView_DeleteItem(p.tree,placeholder);
        TVITEMW item={};item.mask=TVIF_CHILDREN;item.hItem=run.node;item.cChildren=1;TreeView_SetItem(p.tree,&item);
    }
    treeRuns.clear();
}
static HTREEITEM TreeNode(Pane& p,HTREEITEM parent,const wchar_t* name,const wchar_t* path) {
    if (p.treeNodes>=10000) return nullptr;
    auto data=static_cast<TreeFolder*>(Allocate(sizeof(TreeFolder)));
    if (!data) return nullptr;
    data->path=Duplicate(path); data->loaded=false;data->serial=InterlockedIncrement(&treeSerial);
    if (!data->path) { Release(data); return nullptr; }
    TVINSERTSTRUCTW add={}; add.hParent=parent; add.hInsertAfter=IsComputerLocation(path) ? TVI_FIRST : TVI_SORT;
    // Roots keep This PC first, then drives by letter, then other roots; TVI_SORT would order them by label.
    if (parent==TVI_ROOT && !IsComputerLocation(path)) {
        add.hInsertAfter=TVI_FIRST;
        const bool drive=Length(path)==3 && path[1]==L':';
        for (HTREEITEM at=TreeView_GetRoot(p.tree);at;at=TreeView_GetNextSibling(p.tree,at)) {
            auto other=TreeData(p,at); if (!other) continue;
            const bool otherDrive=Length(other->path)==3 && other->path[1]==L':';
            if (IsComputerLocation(other->path) || (drive && otherDrive && towupper(other->path[0])<towupper(path[0])) || (!drive)) add.hInsertAfter=at;
        }
    }
    add.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN;
    add.item.pszText=const_cast<wchar_t*>(name); add.item.lParam=reinterpret_cast<LPARAM>(data);
    add.item.iImage=add.item.iSelectedImage=IsComputerLocation(path) ? 3 : (Length(path)==3 && path[1]==L':') ? 2 : 0; add.item.cChildren=1;
    HTREEITEM node=TreeView_InsertItem(p.tree,&add);
    if (!node) { Release(data->path); Release(data); }
    else ++p.treeNodes;
    return node;
}
static void TreeNote(Pane& p,HTREEITEM parent,const wchar_t* text) {
    TVINSERTSTRUCTW add={}; add.hParent=parent; add.hInsertAfter=TVI_LAST;
    add.item.mask=TVIF_TEXT; add.item.pszText=const_cast<wchar_t*>(text); TreeView_InsertItem(p.tree,&add);
}
static bool PollTreeListings(){
    bool sync[2]={};
    for(size_t i=0;i<treeRuns.size();){auto run=treeRuns[i];if(!run.listing->done.load()){++i;continue;}treeRuns.erase(treeRuns.begin()+i);
        Pane& p=app.panes[run.pane];auto node=TreeData(p,run.node);if(!node||node->serial!=run.serial||run.listing->cancelled)continue;
        HTREEITEM placeholder=TreeView_GetChild(p.tree,run.node);if(placeholder&&!TreeData(p,placeholder))TreeView_DeleteItem(p.tree,placeholder);
        for(const auto& entry:run.listing->rows){if(!(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(entry.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;auto path=Join(node->path,entry.cFileName);bool inserted=path&&TreeNode(p,run.node,entry.cFileName,path);Release(path);if(!inserted){TreeNote(p,run.node,L"More folders - use address bar");break;}}
        if(run.listing->error)TreeNote(p,run.node,L"Folder unavailable");else if(run.listing->state!=ListingState::Complete)TreeNote(p,run.node,L"Listing incomplete - use address bar");
        TVITEMW item={};item.mask=TVIF_CHILDREN;item.hItem=run.node;item.cChildren=TreeView_GetChild(p.tree,run.node)?1:0;TreeView_SetItem(p.tree,&item);sync[run.pane]=true;
    }
    for(unsigned i=0;i<2;++i)if(sync[i]&&app.showTrees&&!app.closing)SyncTree(i);return !treeRuns.empty();
}
static void LoadTreeFolder(Pane& p,HTREEITEM node) {
    auto data=TreeData(p,node); if (!data || data->loaded) return;
    data->loaded=true;
    if (IsComputerLocation(data->path)) return;
    if(app.window){
        try{auto pending=std::make_shared<DirectoryListing>();pending->path=data->path;pending->inspection=1;pending->limit=2000;pending->scanLimit=20000;pending->queryCapacity=false;
            std::thread([pending]{CollectDirectory(*pending);}).detach();treeRuns.push_back({pending,static_cast<unsigned>(&p-app.panes),node,data->serial});TreeNote(p,node,L"Loading folders...");SetTimer(app.window,6,80,nullptr);return;
        }catch(...){data->loaded=false;TreeNote(p,node,L"Folder worker unavailable - expand to retry");return;}
    }
    wchar_t* pattern=Join(data->path,L"*");
    WIN32_FIND_DATAW entry={}; HANDLE find=pattern ? FindFirstFileW(pattern,&entry) : INVALID_HANDLE_VALUE;
    DWORD findError=find==INVALID_HANDLE_VALUE ? (pattern ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY) : ERROR_SUCCESS;
    Release(pattern); unsigned count=0,scanned=0; bool limited=false;
    if (find!=INVALID_HANDLE_VALUE) {
        do {
            if (++scanned>20000) { limited=true; break; }
            if (!(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
                (entry.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) || Equal(entry.cFileName,L".") || Equal(entry.cFileName,L"..")) continue;
            if (count>=2000 || p.treeNodes>=10000) { limited=true; break; }
            auto path=Join(data->path,entry.cFileName);
            bool inserted=path && TreeNode(p,node,entry.cFileName,path);
            Release(path);
            if (!inserted) { limited=true; break; }
            ++count;
        } while (FindNextFileW(find,&entry));
        DWORD error=GetLastError(); FindClose(find);
        if (!limited && error!=ERROR_NO_MORE_FILES) TreeNote(p,node,L"Listing incomplete - use address bar");
    } else if (findError!=ERROR_FILE_NOT_FOUND) TreeNote(p,node,L"Folder unavailable");
    if (limited) TreeNote(p,node,L"More folders - use address bar");
    TVITEMW item={}; item.mask=TVIF_CHILDREN; item.hItem=node;
    item.cChildren=TreeView_GetChild(p.tree,node) ? 1 : 0; TreeView_SetItem(p.tree,&item);
}
static void ResetTreeRoots(Pane& p) {
    if (!p.tree) return;
    p.syncingTree=true; TreeView_DeleteAllItems(p.tree);
    HTREEITEM home=TreeNode(p,TVI_ROOT,ComputerLocation,ComputerLocation);
    if (home) { auto data=TreeData(p,home); data->loaded=true; TVITEMW item={}; item.mask=TVIF_CHILDREN; item.hItem=home; item.cChildren=0; TreeView_SetItem(p.tree,&item); }
    DWORD mask=GetLogicalDrives()&~app.removedMask;
    for (unsigned i=0;i<26;++i) if (mask&(1u<<i)) {
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0},label[80];
        wsprintfW(label,L"%s (%c:)",DriveDescription(GetDriveTypeW(root)),root[0]);
        TreeNode(p,TVI_ROOT,label,root);
    }
    p.syncingTree=false;
}
static HTREEITEM FindTreePath(Pane& p,HTREEITEM node,const wchar_t* path) {
    for (;node;node=TreeView_GetNextSibling(p.tree,node)) {
        auto data=TreeData(p,node); if (data && Equal(data->path,path)) return node;
    }
    return nullptr;
}
static void SyncTree(unsigned index) {
    Pane& p=app.panes[index]; if (!p.tree || p.syncingTree || p.unavailable) return;
    if (p.computer) { p.syncingTree=true; TreeView_SelectItem(p.tree,FindTreePath(p,TreeView_GetRoot(p.tree),ComputerLocation)); p.syncingTree=false; return; }
    auto path=Duplicate(p.path); if (!path) return;
    unsigned length=Length(path),rootLength=0;
    if (length>=3 && path[1]==L':' && path[2]==L'\\') rootLength=3;
    else if (length>4 && path[0]==L'\\' && path[1]==L'\\' && path[2]!=L'?') {
        unsigned at=2; while (path[at] && path[at]!=L'\\') ++at;
        if (path[at]) { ++at; while (path[at] && path[at]!=L'\\') ++at; rootLength=at; }
    }
    if (!rootLength) { Release(path); return; }
    while (length>rootLength && path[length-1]==L'\\') path[--length]=0;
    p.syncingTree=true;
    wchar_t saved=path[rootLength]; path[rootLength]=0;
    HTREEITEM node=FindTreePath(p,TreeView_GetRoot(p.tree),path);
    if (!node) node=TreeNode(p,TVI_ROOT,path,path);
    path[rootLength]=saved;
    unsigned at=rootLength;
    while (node && at<length) {
        if (path[at]==L'\\') ++at;
        if (at>=length) break;
        LoadTreeFolder(p,node); TreeView_Expand(p.tree,node,TVE_EXPAND);
        while (at<length && path[at]!=L'\\') ++at;
        saved=path[at]; path[at]=0;
        HTREEITEM child=FindTreePath(p,TreeView_GetChild(p.tree,node),path);
        path[at]=saved;
        if (!child) { node=nullptr; break; }
        node=child;
    }
    TreeView_SelectItem(p.tree,node);
    if (node) TreeView_EnsureVisible(p.tree,node);
    p.syncingTree=false; Release(path);
}
static bool RefreshPane(unsigned i,bool quiet=true){
    // Preserve the requested location and history commit while old rows are disabled.
    auto pending=listingRuns[i];
    if(pending)return Navigate(i,pending->path.c_str(),quiet,pending->record,pending->historyDirection);
    return Navigate(i,app.panes[i].path,quiet,false);
}
static void RefreshAll(bool reopenUnavailable=true) {
    for (unsigned i=0;i<2;++i) { ReloadDrives(app.panes[i]); if ((!app.panes[i].unavailable || reopenUnavailable) && !RefreshPane(i)) UnavailableTab(i,app.panes[i].path); }
}
static void Go(unsigned i) {
    SetActivePane(i);
    auto text=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t))); if (!text) return;
    GetWindowTextW(app.panes[i].pathEdit,text,PATH_LIMIT); Navigate(i,text); Release(text);
}
static void History(unsigned i,int direction) {
    SetActivePane(i);
    Pane& p=app.panes[i]; auto& history=p.folders[p.selectedTab].history;
    const wchar_t* target=history.Target(direction);
    if (target) Navigate(i,target,false,false,direction);
}
static void NewTab(unsigned i,const wchar_t* folder=nullptr) {
    if(listingRuns[i])return;
    SetActivePane(i);
    Pane& p=app.panes[i];
    if (p.tabCount>=12) { Status(L"Up to 12 folders can be open in each pane."); return; }
    if (!folder) folder=p.path;
    if (!p.folders[p.tabCount].history.Push(folder)) return;
    p.selectedTab=p.tabCount++; p.folders[p.selectedTab].inspection=0; p.folders[p.selectedTab].filter[0]=0; SetWindowTextW(p.filter,L""); UpdateTabs(p);
    if (!Navigate(i,folder,true,false)) UnavailableTab(i,folder);
    SetFocus(p.list);
}
static void UnavailableTab(unsigned index,const wchar_t* path) {
    CancelListing(index);Pane& p=app.panes[index]; p.unavailable=true; CancelPaneSizes(index); ResetEntries(p); p.total=0;
    p.largestSize=0; p.sizeIncomplete=false;
    CopyText(p.path,PATH_LIMIT,path); SetWindowTextW(p.pathEdit,path); UpdateTabs(p);
    SetWindowTextW(p.summary,L"Folder unavailable - reconnect storage or enter another path");
    SetWindowTextW(p.space,L"Unavailable");
    p.syncingTree=true; TreeView_SelectItem(p.tree,nullptr); p.syncingTree=false;
    InvalidateRect(p.list,nullptr,TRUE);
    UpdateLocationControls();
}
static void ReconcileDriveTree(Pane& p,DWORD mask) {
    p.syncingTree=true;
    for (HTREEITEM node=TreeView_GetRoot(p.tree);node;) {
        HTREEITEM next=TreeView_GetNextSibling(p.tree,node);
        auto data=TreeData(p,node);
        DWORD drive=data ? PathDriveMask(data->path) : 0;
        if (drive && !(drive&mask)) TreeView_DeleteItem(p.tree,node);
        node=next;
    }
    for (unsigned i=0;i<26;++i) if (mask&(1u<<i)) {
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0};
        wchar_t label[80]; wsprintfW(label,L"%s (%c:)",DriveDescription(GetDriveTypeW(root)),root[0]);
        if (!FindTreePath(p,TreeView_GetRoot(p.tree),root)) TreeNode(p,TVI_ROOT,label,root);
    }
    p.syncingTree=false;
}
static void StorageRemoved(DWORD mask) {
    if (!mask) return;
    app.removedMask|=mask; app.storageDirty=true;
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i];
        auto pending=listingRuns[i];const wchar_t* requested=pending?pending->path.c_str():p.path;
        DWORD dependency=pending?pending->storageMask:(p.storageMask|PathDriveMask(p.path));
        if (StorageAffects(dependency,mask)) UnavailableTab(i,requested);
        else if(pending&&StorageAffects(p.storageMask|PathDriveMask(p.path),mask)){
            // Keep loading an unaffected destination, but never restore stale
            // fallback rows if that request subsequently fails.
            p.unavailable=true;CancelPaneSizes(i);ResetEntries(p);p.total=0;p.largestSize=0;p.sizeIncomplete=false;UpdateLocationControls();
        }
        ReconcileDriveTree(p,app.driveMask&~app.removedMask);
    }
    if (StorageAffects(app.executableDriveMask,mask)) app.executableStorageLost=true;
    if (app.job && StorageAffects(app.job->storageMask,mask)) {
        app.job->storageDisconnected=true;
        InterlockedExchange(&app.job->canceled,1); SetEvent(app.job->pauseEvent);
        using CancelIo=BOOL(WINAPI*)(HANDLE);
        auto cancel=reinterpret_cast<CancelIo>(reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"CancelSynchronousIo")));
        if (cancel && app.job->thread) cancel(app.job->thread);
        app.paused=false; EnableWindow(app.pause,FALSE); EnableWindow(app.cancel,FALSE);
        Status(L"Storage disconnected - stopping transfer; completed copies are kept");
    } else if (!app.job) Status(app.executableStorageLost ?
        L"Application drive disconnected - workspace changes cannot be saved this session" : L"Storage disconnected - choose another folder or reconnect, then Go");
    if (app.pendingDrop) {
        DWORD dependencies=PathDriveMask(app.pendingDrop->destination);
        for (unsigned i=0;i<app.pendingDrop->files.count;++i) dependencies|=PathDriveMask(app.pendingDrop->files.paths[i]);
        if (StorageAffects(dependencies,mask)) { FreeImportedFiles(app.pendingDrop); app.pendingDrop=nullptr; }
    }
    for (unsigned i=0;i<2;++i) if (app.panes[i].computer&&!listingRuns[i]) ShowComputer(i,true,false);
}
static void StorageTick() {
    // Immediate notifications plus a two-second fallback for missed broadcasts.
    if (++app.storageTicks<8 && !app.storageDirty) return;
    app.storageTicks=0;
    DWORD current=GetLogicalDrives();
    if (!current) return; // API failure must not disconnect all panes.
    auto delta=CompareStorage(app.driveMask,current);
    DWORD dependencies=app.executableStorageLost ? 0 : app.executableDriveMask;
    for (const Pane& p:app.panes) if (!p.unavailable) dependencies|=p.storageMask|PathDriveMask(p.path);
    if (app.job && !app.job->storageDisconnected) dependencies|=app.job->storageMask;
    delta.removed|=dependencies&~current&~app.removedMask;
    if (delta.removed) StorageRemoved(delta.removed);
    app.removedMask&=current;
    app.removedMask&=~delta.arrived;
    bool changed=app.storageDirty || delta.removed || delta.arrived;
    app.driveMask=current; app.storageDirty=false;
    if (!changed) return;
    for (Pane& p:app.panes) {
        ReloadDrives(p,false); ReconcileDriveTree(p,current&~app.removedMask);
        if (p.unavailable && (PathDriveMask(p.path)&current&~app.removedMask))
            SetWindowTextW(p.summary,L"Drive available - choose Go to reopen this folder");
    }
    for (unsigned i=0;i<2;++i) if (app.panes[i].computer&&!listingRuns[i]) ShowComputer(i,true,false);
}
static void DeviceChange(WPARAM event,LPARAM data) {
    if (event==DBT_DEVNODES_CHANGED) { app.storageDirty=true; return; }
    if (event!=DBT_DEVICEARRIVAL && event!=DBT_DEVICEREMOVECOMPLETE && event!=DBT_DEVICEREMOVEPENDING && event!=DBT_DEVICEQUERYREMOVEFAILED) return;
    app.storageDirty=true;
    auto header=reinterpret_cast<const DEV_BROADCAST_HDR*>(data);
    if (!header || header->dbch_size<sizeof(DEV_BROADCAST_VOLUME) || header->dbch_devicetype!=DBT_DEVTYP_VOLUME) return;
    DWORD mask=reinterpret_cast<const DEV_BROADCAST_VOLUME*>(data)->dbcv_unitmask&0x03ffffffu;
    if (event==DBT_DEVICEARRIVAL || event==DBT_DEVICEQUERYREMOVEFAILED) app.removedMask&=~mask;
    else {CancelTreeListings();StorageRemoved(mask);for(auto& pane:app.panes)UpdatePaneSummary(pane);}
}
static void SwitchTab(unsigned i,unsigned selected) {
    Pane& p=app.panes[i]; if (selected>=p.tabCount || selected==p.selectedTab) return;
    p.selectedTab=selected;
    SetWindowTextW(p.filter,p.folders[selected].filter);
    if (!Navigate(i,p.folders[selected].history.Current(),true,false)) UnavailableTab(i,p.folders[selected].history.Current());
    SetActivePane(i);
}
static void CloseTab(unsigned i) {
    Pane& p=app.panes[i]; if (p.tabCount<=1) return;
    unsigned closing=p.selectedTab, fallback=closing ? closing-1 : 1;
    // An unavailable saved tab stays selectable so it can be reconnected or closed.
    SwitchTab(i,fallback); if (p.selectedTab!=fallback) return;
    p.folders[closing].history.Clear();
    for (unsigned n=closing+1;n<p.tabCount;++n) p.folders[n-1]=p.folders[n];
    --p.tabCount; p.folders[p.tabCount]=FolderTab{};
    if (fallback>closing) --p.selectedTab;
    UpdateTabs(p); if(app.window)Layout(); SetFocus(p.list);
}
static void CloseTabAt(unsigned i,unsigned tab){
    Pane& p=app.panes[i];if(tab>=p.tabCount || p.tabCount<=1)return;
    if(tab==p.selectedTab){CloseTab(i);return;}
    p.folders[tab].history.Clear();for(unsigned n=tab+1;n<p.tabCount;++n)p.folders[n-1]=p.folders[n];
    --p.tabCount;p.folders[p.tabCount]=FolderTab{};if(tab<p.selectedTab)--p.selectedTab;
    UpdateTabs(p);if(app.window)Layout();
}
static void DuplicateTab(unsigned i) {
    if(listingRuns[i])return;
    Pane& p=app.panes[i];wchar_t filter[128];CopyText(filter,128,p.folders[p.selectedTab].filter);
    unsigned inspection=p.folders[p.selectedTab].inspection,before=p.tabCount;NewTab(i);
    if(p.tabCount>before){CopyText(p.folders[p.selectedTab].filter,128,filter);p.folders[p.selectedTab].inspection=inspection;SetWindowTextW(p.filter,filter);Navigate(i,p.path,true,false);SetActivePane(i);}
}
static void PaintFolderTabs(HWND h,HDC dc,unsigned pane) {
    RECT client;GetClientRect(h,&client);FillRect(dc,&client,app.stripe);
    auto& p=app.panes[pane];SetBkMode(dc,TRANSPARENT);
    for(unsigned n=0;n<p.tabCount;++n){
        RECT r={};if(!TabCtrl_GetItemRect(h,n,&r))continue;
        r.left+=Scale(2);r.right-=Scale(2);r.top=Scale(2);r.bottom=client.bottom-Scale(1);
        bool selected=n==p.selectedTab;HBRUSH fill=CreateSolidBrush(selected?SURFACE:TINT);
        HPEN edge=CreatePen(PS_SOLID,1,selected?BORDER:TINT);auto oldB=SelectObject(dc,fill),oldP=SelectObject(dc,edge);
        RoundRect(dc,r.left,r.top,r.right,r.bottom,Scale(6),Scale(6));SelectObject(dc,oldB);SelectObject(dc,oldP);DeleteObject(fill);DeleteObject(edge);
        if(selected){RECT mark={r.left+Scale(8),r.bottom-Scale(3),r.right-Scale(8),r.bottom-Scale(1)};HBRUSH b=CreateSolidBrush(ACCENT);FillRect(dc,&mark,b);DeleteObject(b);}
        if(app.icons)ImageList_Draw(app.icons,0,dc,r.left+Scale(8),r.top+(r.bottom-r.top-Scale(18))/2,ILD_TRANSPARENT);
        wchar_t title[80]={};TCITEMW item={};item.mask=TCIF_TEXT;item.pszText=title;item.cchTextMax=80;TabCtrl_GetItem(h,n,&item);
        RECT text=r;text.left+=Scale(32);text.right-=Scale(30);text.bottom-=Scale(2);
        auto old=SelectObject(dc,selected?app.bold:app.font);SetTextColor(dc,selected?INK:MUTED);DrawTextW(dc,title,-1,&text,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);
        HPEN cross=CreatePen(PS_SOLID,Scale(2),selected?INK:MUTED);auto previous=SelectObject(dc,cross);
        int cx=r.right-Scale(15),cy=(r.top+r.bottom)/2;
        MoveToEx(dc,cx-Scale(3),cy-Scale(3),nullptr);LineTo(dc,cx+Scale(4),cy+Scale(4));MoveToEx(dc,cx+Scale(3),cy-Scale(3),nullptr);LineTo(dc,cx-Scale(4),cy+Scale(4));SelectObject(dc,previous);DeleteObject(cross);
        if(selected && GetFocus()==h){InflateRect(&r,-Scale(4),-Scale(4));DrawFocusRect(dc,&r);}
    }
}
static LRESULT CALLBACK FolderTabsFeedback(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);PaintFolderTabs(h,dc,static_cast<unsigned>(id));EndPaint(h,&ps);return 0;}
    if(message==WM_SETFOCUS || message==WM_KILLFOCUS)InvalidateRect(h,nullptr,FALSE);
    if(message==WM_LBUTTONDOWN){TCHITTESTINFO hit={};hit.pt={static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};int n=TabCtrl_HitTest(h,&hit);RECT r={};
        if(n>=0 && TabCtrl_GetItemRect(h,n,&r) && hit.pt.x>=r.right-Scale(28) && hit.pt.x<r.right){SetActivePane(static_cast<unsigned>(id));CloseTabAt(static_cast<unsigned>(id),static_cast<unsigned>(n));return 0;}}
    if(message==WM_MBUTTONUP){TCHITTESTINFO hit={};hit.pt={static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};int n=TabCtrl_HitTest(h,&hit);
        if(n>=0){CloseTabAt(static_cast<unsigned>(id),static_cast<unsigned>(n));}return 0;}
    if(message==WM_NCDESTROY)RemoveWindowSubclass(h,FolderTabsFeedback,id);
    return DefSubclassProc(h,message,w,l);
}
// The ribbon page tabs (Home, Inspect, Tools, Options) in house style: flat labels, the open page in semibold ink with an
// accent underline, a hairline under the strip. High Contrast keeps the system tab control.
static LRESULT CALLBACK RibbonTabsFeedback(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(!app.highContrast && message==WM_ERASEBKGND)return 1;
    if(!app.highContrast && message==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT client;GetClientRect(h,&client);FillRect(dc,&client,app.white);SetBkMode(dc,TRANSPARENT);
        const int selected=TabCtrl_GetCurSel(h);
        for(int n=0;n<TabCtrl_GetItemCount(h);++n){RECT r={};if(!TabCtrl_GetItemRect(h,n,&r))continue;r.top=client.top;r.bottom=client.bottom;
            wchar_t title[40]={};TCITEMW item={};item.mask=TCIF_TEXT;item.pszText=title;item.cchTextMax=40;TabCtrl_GetItem(h,n,&item);
            auto old=SelectObject(dc,n==selected?app.bold:app.font);SetTextColor(dc,n==selected?INK:MUTED);DrawTextW(dc,title,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,old);
            if(n==selected){RECT mark={r.left+Scale(12),r.bottom-Scale(3),r.right-Scale(12),r.bottom};HBRUSH b=CreateSolidBrush(ACCENT);FillRect(dc,&mark,b);DeleteObject(b);if(GetFocus()==h){InflateRect(&r,-Scale(4),-Scale(3));DrawFocusRect(dc,&r);}}}
        RECT rule={client.left,client.bottom-1,client.right,client.bottom};HBRUSH line=CreateSolidBrush(BORDER);FillRect(dc,&rule,line);DeleteObject(line);EndPaint(h,&ps);return 0;}
    if(message==WM_SETFOCUS || message==WM_KILLFOCUS)InvalidateRect(h,nullptr,FALSE);
    if(message==WM_NCDESTROY)RemoveWindowSubclass(h,RibbonTabsFeedback,0);
    return DefSubclassProc(h,message,w,l);
}
static void Filter(unsigned i) {
    Pane& p=app.panes[i]; wchar_t text[128]={}; GetWindowTextW(p.filter,text,128);
    CopyText(p.folders[p.selectedTab].filter,128,text); RefreshPane(i,false); SetActivePane(i);
}
static void AddFavorite() {
    if(listingRuns[app.active])return;
    const wchar_t* path=app.panes[app.active].path;
    for (unsigned i=0;i<app.bookmarkCount;++i) if (Equal(path,app.bookmarks[i])) return;
    if (app.bookmarkCount>=12) { Status(L"The 12 session favorites are full. Favorites reset when the app closes."); return; }
    auto copy=Duplicate(path); if (copy) app.bookmarks[app.bookmarkCount++]=copy;
}
static void Favorites() {
    HMENU menu=CreatePopupMenu(); if (!menu) return;
    AppendMenuW(menu,MF_STRING|(listingRuns[app.active]?MF_GRAYED:0),ID_ADD_FAVORITE,L"Add current folder to session favorites");
    if (app.bookmarkCount) AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    for (unsigned i=0;i<app.bookmarkCount;++i) AppendMenuW(menu,MF_STRING,ID_BOOKMARK0+i,app.bookmarks[i]);
    POINT point; GetCursorPos(&point);
    UINT id=static_cast<UINT>(TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,app.window,nullptr));
    DestroyMenu(menu);
    if (id==ID_ADD_FAVORITE) AddFavorite();
    else if (id>=ID_BOOKMARK0 && id<ID_BOOKMARK0+app.bookmarkCount) Navigate(app.active,app.bookmarks[id-ID_BOOKMARK0]);
}
static void Up(unsigned i) {
    if(listingRuns[i])return;
    SetActivePane(i);
    if (app.panes[i].computer) return;
    if (IsFilesystemRoot(app.panes[i].path)) { Navigate(i,ComputerLocation); return; }
    auto path=Duplicate(app.panes[i].path); if (!path) return;
    unsigned n=Length(path); while (n>3 && (path[n-1]==L'\\' || path[n-1]==L'/')) path[--n]=0;
    while (n>3 && path[n-1]!=L'\\' && path[n-1]!=L'/') path[--n]=0;
    Navigate(i,path); Release(path);
}
static FileEntry* GetEntry(Pane& pane,int row) {
    LVITEMW item={}; item.mask=LVIF_PARAM; item.iItem=row;
    return ListView_GetItem(pane.list,&item) ? reinterpret_cast<FileEntry*>(item.lParam) : nullptr;
}
// The row whose name is exactly this one. The search starts after the previous result's row, because results
// mostly arrive in row order, so a large folder is not scanned from the top for every folder size.
static int FindSizedRow(Pane& p,const wchar_t* name) {
    LVFINDINFOW find={}; find.flags=LVFI_STRING|LVFI_WRAP; find.psz=name; // LVFI_STRING ignores case
    const int start=p.sizeHint<ListView_GetItemCount(p.list) ? p.sizeHint : -1,first=ListView_FindItem(p.list,start,&find);
    for (int row=first;row>=0;) {
        auto entry=GetEntry(p,row);
        if (entry && CompareStringOrdinal(entry->name,-1,name,-1,FALSE)==CSTR_EQUAL) { p.sizeHint=row; return row; }
        row=ListView_FindItem(p.list,row,&find); if (row==first) break;
    }
    return -1;
}
static void EnterSelection(unsigned i) {
    Pane& p=app.panes[i]; const unsigned selected=ListView_GetSelectedCount(p.list);
    if (!selected || p.unavailable || listingRuns[i]) return;
    if (p.computer) {
        if (selected!=1) { Status(L"Select one drive to open."); return; }
        auto e=GetEntry(p,ListView_GetNextItem(p.list,-1,LVNI_SELECTED));
        auto path=e ? Duplicate(e->name) : nullptr; if (path) Navigate(i,path); Release(path); return;
    }
    // Capture paths before confirmation: a nested dialog may change the live selection.
    auto files=SelectedPaths(i);
    if (files.count!=selected) { FreeShellPaths(files); Status(L"The selection could not be read. Select at most 4,096 items and try again."); return; }
    DWORD singleAttrs=0;
    auto validate=[&]() {
        for (unsigned n=0;n<files.count;++n) {
            DWORD attrs=GetFileAttributesW(files.paths[n]);
            if (attrs==INVALID_FILE_ATTRIBUTES) { Alert(L"A selected item is no longer available. Nothing was opened.",GetLastError()); return false; }
            singleAttrs=attrs;
            if (files.count>1 && (attrs&FILE_ATTRIBUTE_DIRECTORY)) { Status(L"Select one folder to browse, or select only files to open them together. Nothing was opened."); return false; }
        }
        return true;
    };
    if (!validate()) { FreeShellPaths(files); return; }
    if (files.count==1 && (singleAttrs&FILE_ATTRIBUTE_DIRECTORY)) Navigate(i,files.paths[0]);
    else {
        bool proceed=true;
        if (files.count>=10) {
            std::wstring question=L"Open all "+std::to_wstring(files.count)+L" selected files in their associated apps?";
            proceed=UiAsk(app.window,question.c_str(),L"Open selected files",MB_YESNO|MB_ICONQUESTION)==IDYES;
        }
        if (proceed && validate()) {
            unsigned failures=0;DWORD error=0;
            for (unsigned n=0;n<files.count;++n) if (!OpenShellFile(app.window,files.paths[n])) { if (!failures) error=GetLastError(); ++failures; }
            if (failures) { std::wstring text=std::to_wstring(failures)+L" selected file(s) could not be opened. Their associated app or Shell service may be unavailable."; Alert(text.c_str(),error); }
        }
    }
    FreeShellPaths(files);
}
static void CancelPaneSizes(unsigned index) {
    Pane& p=app.panes[index]; ++p.sizeGeneration; CancelSizeScan(index); p.sizesRunning=false;
    for (int row=0;row<ListView_GetItemCount(p.list);++row) {
        auto entry=GetEntry(p,row);
        if (entry && entry->sizeState==FolderSizeState::Pending) {
            entry->sizeState=FolderSizeState::NotScanned; ListView_SetItemText(p.list,row,1,const_cast<wchar_t*>(L"Not scanned"));
        }
    }
}
static void CompletePaneSizes(unsigned index) {
    Pane& p=app.panes[index]; p.sizesRunning=false;
    for (int row=0;row<ListView_GetItemCount(p.list);++row) {
        auto entry=GetEntry(p,row);
        if (entry && (entry->attributes&FILE_ATTRIBUTE_DIRECTORY) && entry->sizeState!=FolderSizeState::Complete) {
            p.sizeIncomplete=true;
            if (entry->sizeState==FolderSizeState::Pending) {
                entry->sizeState=FolderSizeState::NotScanned; ListView_SetItemText(p.list,row,1,const_cast<wchar_t*>(L"Not scanned"));
            }
        }
    }
    UpdatePaneSummary(p); InvalidateRect(p.list,nullptr,FALSE);
}
static void BeginSizeScan(unsigned index,const wchar_t* canonical) {
    Pane& p=app.panes[index]; CancelPaneSizes(index);
    if (!app.sizeService || app.closing || app.job || !app.autoSizes || !p.path[0] || p.computer || p.unavailable) return;
    auto request=static_cast<SizeRequest*>(Allocate(sizeof(SizeRequest)));
    if (!request) { p.sizeIncomplete=true; UpdatePaneSummary(p); return; }
    request->pane=index; request->generation=p.sizeGeneration;
    request->canonical=canonical && *canonical;
    request->root=Duplicate(request->canonical ? canonical : p.path);
    SizeItem** tail=&request->first; unsigned count=0; p.largestSize=0; p.sizeIncomplete=false;
    for (int row=0;row<ListView_GetItemCount(p.list);++row) {
        auto entry=GetEntry(p,row); if (!entry) continue;
        if (!(entry->attributes&FILE_ATTRIBUTE_DIRECTORY)) { if (entry->size>p.largestSize) p.largestSize=entry->size; continue; }
        entry->size=0; entry->sizeState=FolderSizeState::NotScanned;
        if (request->root && !(entry->attributes&FILE_ATTRIBUTE_REPARSE_POINT) && count<2048) {
            auto item=static_cast<SizeItem*>(Allocate(sizeof(SizeItem)));
            if (item) { CopyText(item->name,260,entry->name); *tail=item; tail=&item->next; ++count; entry->sizeState=FolderSizeState::Pending; }
        }
        ListView_SetItemText(p.list,row,1,const_cast<wchar_t*>(entry->sizeState==FolderSizeState::Pending ? L"Scanning..." : L"Not scanned"));
        if (entry->sizeState==FolderSizeState::NotScanned) p.sizeIncomplete=true;
    }
    p.sizesRunning=count!=0; UpdatePaneSummary(p); InvalidateRect(p.list,nullptr,FALSE);
    if (count) SubmitSizeRequest(request); else FreeSizeRequest(request);
}
// The folder tree's selection is the house tint across the whole row, focused or not, instead of the stock grey band.
static LRESULT DrawTreeSelection(NMTVCUSTOMDRAW* draw,Pane& p) {
    if (draw->nmcd.dwDrawStage==CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (draw->nmcd.dwDrawStage!=CDDS_ITEMPREPAINT || !(draw->nmcd.uItemState&CDIS_SELECTED)) return CDRF_DODEFAULT;
    COLORREF selection=ColorRef(UiColors().selection); RECT row={},client={};
    if (TreeView_GetItemRect(p.tree,reinterpret_cast<HTREEITEM>(draw->nmcd.dwItemSpec),&row,FALSE) && GetClientRect(p.tree,&client)) {
        row.left=client.left; row.right=client.right; HBRUSH band=CreateSolidBrush(selection); FillRect(draw->nmcd.hdc,&row,band); DeleteObject(band);
    }
    draw->clrTextBk=selection; draw->clrText=INK; draw->nmcd.uItemState&=~(CDIS_SELECTED|CDIS_FOCUS);
    return CDRF_NEWFONT;
}
static LRESULT DrawSizeBar(NMLVCUSTOMDRAW* draw,Pane& p) {
    if (draw->nmcd.dwDrawStage==CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    // A LVS_SHOWSELALWAYS list can report CDIS_SELECTED for every row, so ask the list itself.
    bool selected=draw->nmcd.dwDrawStage>=CDDS_ITEM && ListView_GetItemState(p.list,static_cast<int>(draw->nmcd.dwItemSpec),LVIS_SELECTED)!=0;
    if (draw->nmcd.dwDrawStage==CDDS_ITEMPREPAINT) {
        if (!(selected || (draw->nmcd.uItemState&CDIS_HOT))) draw->clrTextBk=(draw->nmcd.dwItemSpec&1) ? STRIPE : SURFACE;
        if (!selected) draw->clrText=INK;
        return CDRF_NOTIFYPOSTPAINT;
    }
    // Let Windows paint the entire row first, including themed selection and
    // focus. Painting a whole cell with COLOR_HIGHLIGHT mismatches that theme.
    if (draw->nmcd.dwDrawStage!=CDDS_ITEMPOSTPAINT) return CDRF_DODEFAULT;
    int row=static_cast<int>(draw->nmcd.dwItemSpec); auto entry=GetEntry(p,row);
    if (!entry || entry->sizeState==FolderSizeState::Pending || entry->sizeState==FolderSizeState::NotScanned) return CDRF_DODEFAULT;
    // Pending/unscanned status is already shown as text in the Size column.
    RECT box={}; if (!ListView_GetSubItemRect(p.list,row,2,LVIR_BOUNDS,&box)) return CDRF_DODEFAULT;
    // The usage text ("69% used") sits left of the bar: start the bar after the measured text, never over it.
    int lead=Scale(6);
    if (p.computer) {
        wchar_t usage[64]={}; ListView_GetItemText(p.list,row,2,usage,64); SIZE size={};
        HGDIOBJ old=SelectObject(draw->nmcd.hdc,reinterpret_cast<HFONT>(SendMessageW(p.list,WM_GETFONT,0,0)));
        GetTextExtentPoint32W(draw->nmcd.hdc,usage,lstrlenW(usage),&size); SelectObject(draw->nmcd.hdc,old); lead=size.cx+Scale(16);
    }
    box.left+=lead; box.right-=Scale(6);
    int height=Scale(6),available=box.bottom-box.top-Scale(4);
    if (height>available) height=available;
    if (box.right<=box.left || height<=0) return CDRF_DODEFAULT;
    box.top+=(box.bottom-box.top-height)/2; box.bottom=box.top+height;
    UiColors colors;
    COLORREF trackColor=ColorRef(colors.sizeTrack);
    COLORREF barColor=ACCENT; // one colour for every bar; an incomplete size already reads ">= " in the Size column
    if (app.highContrast) {
        trackColor=GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW);
        barColor=GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT);
    }
    if(p.computer && !app.highContrast){const unsigned full=RatioPixels(entry->used,entry->capacity,100);if(full>=90)barColor=ColorRef(UiColors().danger);else if(full>=80)barColor=RGB(201,138,18);} // a drive filling up turns amber, then red
    HBRUSH track=CreateSolidBrush(trackColor),bar=CreateSolidBrush(barColor);
    if (track) FillRect(draw->nmcd.hdc,&box,track);
    if (bar) {
        if (app.highContrast) FrameRect(draw->nmcd.hdc,&box,bar);
        RECT fill=box;
        fill.right=fill.left+static_cast<LONG>((p.computer ? RatioPixels(entry->used,entry->capacity,static_cast<unsigned>(box.right-box.left)) : SizeBarPixels(entry->size,p.largestSize,static_cast<unsigned>(box.right-box.left),app.logSizes)));
        if (fill.right>fill.left) FillRect(draw->nmcd.hdc,&fill,bar);
    }
    if (track) DeleteObject(track);
    if (bar) DeleteObject(bar);
    return CDRF_DODEFAULT;
}
static void UpdateFailureButtons() {
    unsigned count=CountFailures(app.failed); wchar_t caption[80]; wsprintfW(caption,L"Failures (%u)",count);
    SetWindowTextW(app.failures,caption); EnableWindow(app.failures,count!=0);
    EnableWindow(app.retry,count!=0 && !app.job);
    HMENU menu=commandMenu;
    if (menu) {
        EnableMenuItem(menu,ID_FAILURES,MF_BYCOMMAND|(count ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(menu,ID_RETRY,MF_BYCOMMAND|(count && !app.job ? MF_ENABLED : MF_GRAYED));
    }
}
static void JobControls(bool busy) {
    HWND controls[]={app.copyRight,app.copyLeft,app.verify,app.logging,app.folder,app.rename,app.help,app.cutFiles,app.pasteFiles,app.deleteFiles,app.toolsButton};
    for (HWND c:controls) EnableWindow(c,!busy);
    EnableWindow(app.pause,busy); EnableWindow(app.cancel,busy);
    EnableWindow(app.transfers,!busy); EnableWindow(app.sizes,!busy && app.sizeService);
    UpdateFailureButtons();
    if (commandMenu) EnableMenuItem(commandMenu,ID_TRANSFERS,MF_BYCOMMAND|(busy ? MF_GRAYED : MF_ENABLED));
    HMENU menu=commandMenu;
    if (menu) {
        const UINT commands[]={ID_COPY_ACTIVE,ID_COPY_RIGHT,ID_COPY_LEFT,ID_NEW_FOLDER,ID_RENAME,ID_DETAILS,ID_CUT,ID_DELETE,ID_SHELL_PASTE,ID_SEARCH,ID_STREAMS,ID_PROFILES,ID_SHADOWS,ID_HISTORY,ID_COMPARE,ID_CHECKSUMS};
        for (UINT id:commands) EnableMenuItem(menu,id,MF_BYCOMMAND|(busy ? MF_GRAYED : MF_ENABLED));
        EnableMenuItem(menu,ID_PAUSE,MF_BYCOMMAND|(busy ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(menu,ID_CANCEL,MF_BYCOMMAND|(busy ? MF_ENABLED : MF_GRAYED));
        DrawMenuBar(app.window);
    }
    UpdateLocationControls();
}
static void RememberJobLog(const Job& job) {
    if (job.log!=INVALID_HANDLE_VALUE) CopyText(app.lastLog,PATH_LIMIT,job.logPath);
}
static void LaunchJob(Job* j) {
    j->storageMask=StorageMaskForPath(j->sourceLabel)|StorageMaskForPath(j->destinationLabel);
    for (Task* task=j->first;task;task=task->next) j->storageMask|=StorageMaskForPath(task->source)|StorageMaskForPath(task->destination);
    if (SendMessageW(app.logging,BM_GETCHECK,0,0)==BST_CHECKED && !OpenJobLog(j)) {
        if (UiAsk(app.window,L"The transfer log could not be created in %LOCALAPPDATA%\\Waymark\\Logs. Continue without a complete log?",L"Log unavailable",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) { FreeJob(j); return; }
        j->logFailed=true;
    }
    DWORD available=GetLogicalDrives();
    if (j->storageMask&(app.removedMask|(available ? ~available&0x03ffffffu : 0))) {
        FreeJob(j); Alert(L"Storage disconnected before the transfer started. Reopen the folders and review the transfer again.",ERROR_DEVICE_NOT_CONNECTED); return;
    }
    RememberJobLog(*j);
    for (unsigned i=0;i<2;++i) { CancelPaneSizes(i); UpdatePaneSummary(app.panes[i]); }
    app.showTransfers=true; Layout();
    app.job=j; app.paused=false; SetWindowTextW(app.pause,L"Pause"); JobControls(true);
    Status(L"Scanning selected items..."); SetWindowTextW(app.summary,L"Read-only preflight. Review the results before copying starts.");
    app.haveStats=false; InvalidateRect(app.card,nullptr,FALSE);
    j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr);
    if (!j->thread) { DWORD error=GetLastError(); app.job=nullptr; FreeJob(j); JobControls(false); Alert(L"The transfer could not be started.",error); }
    else { SetThreadExecutionState(ES_CONTINUOUS|ES_SYSTEM_REQUIRED); progress_card::taskbarProgress(app.window,0,0,TBPF_INDETERMINATE); } // a long copy must not be cut by sleep
}
constexpr unsigned MaxSelection=4096; // one transfer, clipboard list or delete review
// What to tell the user when a selection gave no paths: too many items is a different problem from none.
static const wchar_t* SelectionHint(unsigned selected,const wchar_t* none) {
    return selected>MaxSelection ? L"Select at most 4,096 files or folders at a time, then repeat this for the rest." : none;
}
static void StartCopy(unsigned source) {
    if (app.job || app.closing) return;
    if (!RequireFolder(source) || !RequireFolder(1-source)) return;
    SetActivePane(source);
    auto files=SelectedPaths(source);
    if (!files.count) Status(SelectionHint(ListView_GetSelectedCount(app.panes[source].list),L"Select files or folders in the source pane first."));
    else ImportFiles(files,app.panes[1-source].path);
    FreeShellPaths(files);
}

static ShellPaths SelectedPaths(unsigned index) {
    ShellPaths files={}; Pane& p=app.panes[index]; int count=static_cast<int>(ListView_GetSelectedCount(p.list));
    if (p.computer || p.unavailable || listingRuns[index]) return files;
    if (count<1 || static_cast<unsigned>(count)>MaxSelection) return files;
    files.paths=static_cast<wchar_t**>(Allocate(static_cast<SIZE_T>(count)*sizeof(wchar_t*)));
    if (!files.paths) return files;
    for (int row=ListView_GetNextItem(p.list,-1,LVNI_SELECTED);row>=0;row=ListView_GetNextItem(p.list,row,LVNI_SELECTED)) {
        auto e=GetEntry(p,row); auto path=e ? Join(p.path,e->name) : nullptr;
        if (!path) { FreeShellPaths(files); return files; }
        files.paths[files.count++]=path;
    }
    return files;
}
static void OpenWithSelection() {
    Pane& p=app.panes[app.active];
    if (p.computer || p.unavailable || listingRuns[app.active] || ListView_GetSelectedCount(p.list)!=1) return;
    auto files=SelectedPaths(app.active);
    if (files.count==1) {
        DWORD attrs=GetFileAttributesW(files.paths[0]);
        if (attrs==INVALID_FILE_ATTRIBUTES) Alert(L"The selected file is no longer available.",GetLastError());
        else if (!(attrs&FILE_ATTRIBUTE_DIRECTORY)) {
            HRESULT result=OpenShellWithFile(app.window,files.paths[0]);
            if (FAILED(result) && result!=HRESULT_FROM_WIN32(ERROR_CANCELLED)) Alert(L"Windows Open with is unavailable for this file. Its Shell service may be unavailable.",HRESULT_FACILITY(result)==FACILITY_WIN32 ? HRESULT_CODE(result) : 0);
        }
    }
    FreeShellPaths(files);
}
static void RunArchive(bool extract) {
    if(app.job || app.closing || archiveDialogActive || !IsWindowEnabled(app.window))return;
    Pane& pane=app.panes[app.active];if(pane.computer || pane.unavailable || listingRuns[app.active])return;
    const auto selected=ListView_GetSelectedCount(pane.list);
    auto first=GetEntry(pane,ListView_GetNextItem(pane.list,-1,LVNI_SELECTED));
    if(!selected || (extract && (selected!=1 || !first || (first->attributes&FILE_ATTRIBUTE_DIRECTORY)))){Status(extract?L"Select exactly one archive file to decompress.":L"Select files or folders to compress.");return;}
    if(!archiveHooks.run && !archiveDialogFixture){Status(L"The archive engine is unavailable. No work was launched.");return;}
    auto files=SelectedPaths(app.active);if(!files.count){Status(SelectionHint(selected,L"The selection could not be captured. Select available items and retry."));return;}
    archive_ui::Request request;request.extract=extract;
    try {
        for(unsigned i=0;i<files.count;++i)request.sources.emplace_back(files.paths[i]);
        FreeShellPaths(files);
        std::wstring name=selected==1&&first?first->name:L"Archive";if(extract || (selected==1&&first&&!(first->attributes&FILE_ATTRIBUTE_DIRECTORY))){const auto dot=name.find_last_of(L'.');if(dot!=std::wstring::npos && dot>0)name.resize(dot);}if(name.empty())name=L"Archive";
        if (extract && Equal(name.c_str(),first->name)) name+=L" - extracted";
        const auto target=std::unique_ptr<wchar_t,void(*)(void*)>(Join(pane.path,(name+(extract?L"":L".zip")).c_str()),Release);
        if (!target) { Status(L"The default archive destination could not be prepared."); return; }
        request.target=target.get();
        wchar_t module[PATH_LIMIT]{};const DWORD length=GetModuleFileNameW(nullptr,module,PATH_LIMIT);if(!length||length>=PATH_LIMIT){Status(L"Cannot determine the pinned archive engine location. Nothing was launched.");return;}
        std::wstring path(module,length);const auto slash=path.find_last_of(L"\\/");if(slash==std::wstring::npos){Status(L"Cannot determine the archive engine folder. Nothing was launched.");return;}request.options.enginePath=path.substr(0,slash+1)+L"Archive\\7z.dll";
        for(unsigned i=0;i<2;++i)CancelPaneSizes(i);
        struct Active {Active(){archiveDialogActive=true;}~Active(){archiveDialogActive=false;}} active;
        const auto result=archiveDialogFixture?archiveDialogFixture(request):archive_ui::show(app.window,app.instance,std::move(request),archiveHooks,app.dpi);
        const auto summary=archive_ui::resultText(result);Status(summary.c_str());
        if(!archiveDialogFixture&&(result.status==archive_engine::Status::Complete||result.status==archive_engine::Status::Partial))RefreshAll();
    } catch(...) {FreeShellPaths(files);UiAsk(app.window,L"Archive options could not be prepared. Review the current operation before retrying.",L"Archive operation",MB_OK|MB_ICONERROR);}
}
static void EnableProductionArchives(){
    archiveHooks.pick=archive_ui::pickDestination;
    archiveHooks.run=[](archive_ui::Request& request){return request.extract?archive_engine::Extract(request.sources.front(),request.target,request.options):archive_engine::Compress(request.sources,request.target,request.format,request.options);};
    archiveHooks.confirm=[](const std::wstring& warning){return UiAsk(GetActiveWindow(),warning.c_str(),L"Confirm archive replacement",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;};
    archiveHooks.openFolder=[](const std::wstring& path){return OpenShellFile(GetActiveWindow(),path.c_str());};
}
static void CopySelectionToClipboard(bool cut=false) {
    if (cut && app.job) return;
    if (!RequireFolder(app.active)) return;
    auto files=SelectedPaths(app.active);
    if (!files.count) Status(SelectionHint(ListView_GetSelectedCount(app.panes[app.active].list),L"Select files or folders first."));
    else if (!CopyShellFiles(app.window,files,cut)) Alert(L"Files could not be placed on the Windows clipboard.",ERROR_CLIPBOARD_NOT_OPEN);
    else {
        for (Pane& pane:app.panes) ListView_SetItemState(pane.list,-1,0,LVIS_CUT);
        if (cut) {
            Pane& pane=app.panes[app.active];
            for (int row=ListView_GetNextItem(pane.list,-1,LVNI_SELECTED);row>=0;row=ListView_GetNextItem(pane.list,row,LVNI_SELECTED)) ListView_SetItemState(pane.list,row,LVIS_CUT,LVIS_CUT);
        }
        app.cutSequence=cut ? GetClipboardSequenceNumber() : 0;
        if (!app.job) Status(cut ? L"Cut selection queued on clipboard; Ctrl+V reviews a verified move" : L"File paths copied to clipboard; Ctrl+V reviews copying their data");
    }
    FreeShellPaths(files);
}
static void ImportFiles(const ShellPaths& files,const wchar_t* destination,bool moving,DWORD sequence) {
    if (IsComputerLocation(destination)) { Status(L"Open a drive and a destination folder before copying or pasting files."); return; }
    if (app.closing || (app.job && app.queuedCount>=8)) { Status(app.closing ? L"WayFile is closing." : L"Eight transfers are already waiting. Add more when one of them has started."); return; }
    if (!files.count || files.count>MaxSelection) return;
    auto j=PrepareFileJob(files,destination,moving,SendMessageW(app.verify,BM_GETCHECK,0,0)==BST_CHECKED,0);
    if (!j) { Alert(L"The selection includes an unavailable path, overlapping sources, duplicate destination names, or a destination inside its source. Choose accessible different folders.",GetLastError()); return; }
    j->window=app.window; j->clipboardSequence=sequence;
    for(const auto& pane:app.panes)if(pane.listingState!=ListingState::Complete)for(unsigned i=0;i<files.count;++i)if(Within(files.paths[i],pane.path))j->listingIncomplete=true;
    if (app.job) {
        app.queued[app.queuedCount++]=j; wchar_t text[160];
        wsprintfW(text,L"Queued: %u transfer(s) start after this one, each with its own review.",app.queuedCount); SetWindowTextW(app.summary,text); return;
    }
    LaunchJob(j);
}
// intoSelected: paste into the one selected folder instead of the open folder.
static void PasteFiles(bool intoSelected=false) {
    if (app.job || app.closing) return;
    if (!RequireFolder(app.active)) return;
    Pane& p=app.panes[app.active]; wchar_t* into=nullptr;
    if (intoSelected) {
        auto e=ListView_GetSelectedCount(p.list)==1 ? GetEntry(p,ListView_GetNextItem(p.list,-1,LVNI_SELECTED)) : nullptr;
        if (!e || !(e->attributes&FILE_ATTRIBUTE_DIRECTORY) || !(into=Join(p.path,e->name))) return;
    }
    ShellPaths files={}; bool cut=false; DWORD sequence=0;
    if (!ReadShellClipboard(app.window,files,&cut,&sequence)) UiAsk(app.window,L"The clipboard has no supported filesystem file list. Copy files in Explorer first. Virtual objects and text paths are not pasted as files.",L"Paste files",MB_OK|MB_ICONINFORMATION);
    else ImportFiles(files,into ? into : p.path,cut,sequence);
    FreeShellPaths(files); Release(into);
}
static wchar_t* DropFolder(POINT screen) {
    if (app.closing || app.job || archiveDialogActive || !IsWindowEnabled(app.window)) return nullptr;
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i]; RECT rect={};
        if (IsWindowVisible(p.list) && GetWindowRect(p.list,&rect) && PtInRect(&rect,screen)) {
            if (p.computer || p.unavailable || listingRuns[i]) return nullptr;
            // A file-list drop always targets the displayed pane address. Tree
            // nodes are the explicit way to target a particular subfolder.
            return Duplicate(p.path);
        }
        if (IsWindowVisible(p.tree) && GetWindowRect(p.tree,&rect) && PtInRect(&rect,screen)) {
            POINT point=screen; ScreenToClient(p.tree,&point); TVHITTESTINFO hit={}; hit.pt=point;
            HTREEITEM node=TreeView_HitTest(p.tree,&hit); auto data=node ? TreeData(p,node) : nullptr;
            return data && !IsComputerLocation(data->path) ? Duplicate(data->path) : nullptr;
        }
    }
    return nullptr;
}
static void Properties() {
    Pane& p=app.panes[app.active]; int row=ListView_GetNextItem(p.list,-1,LVNI_SELECTED);
    auto entry=row>=0 ? GetEntry(p,row) : nullptr;
    if (p.computer && !entry) return;
    auto path=entry ? (p.computer ? Duplicate(entry->name) : Join(p.path,entry->name)) : Duplicate(p.path);
    if (path && !OpenShellFile(app.window,path,true)) Alert(L"Windows Properties is unavailable for this item.",GetLastError());
    Release(path);
}
static wchar_t Upper(wchar_t c) { return c>=L'a' && c<=L'z' ? static_cast<wchar_t>(c-32) : c; }
// Handles window messages for a while (background listings report through them). Returns false if the app
// was asked to quit; WM_QUIT is posted again so the main loop still ends.
static bool PumpFor(DWORD milliseconds) {
    const ULONGLONG end=GetTickCount64()+milliseconds;
    for (;;) {
        MSG message;
        while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            if (message.message==WM_QUIT) { PostQuitMessage(static_cast<int>(message.wParam)); return false; }
            TranslateMessage(&message); DispatchMessageW(&message);
        }
        const ULONGLONG now=GetTickCount64(); if (now>=end) return true;
        MsgWaitForMultipleObjects(0,nullptr,FALSE,static_cast<DWORD>(end-now),QS_ALLINPUT);
    }
}
// Safe removal: close Waymark's own views of the drive, then lock and dismount it.
static void SafelyRemoveDrive() {
    if (app.job) { Alert(L"Wait for the transfer to finish before removing a drive.",ERROR_BUSY); return; }
    Pane& p=app.panes[app.active]; wchar_t letter=0;
    if (!p.computer && p.path[0] && p.path[1]==L':') letter=Upper(p.path[0]);
    else if (p.computer) { int row=ListView_GetNextItem(p.list,-1,LVNI_SELECTED); auto e=row>=0 ? GetEntry(p,row) : nullptr; if (e && e->name[1]==L':') letter=Upper(e->name[0]); }
    if (letter<L'A' || letter>L'Z') { Alert(L"Open a folder on the drive, or select the drive in This PC, then choose Safely remove drive.",ERROR_INVALID_DRIVE); return; }
    wchar_t root[]={letter,L':',L'\\',0},windows[MAX_PATH]={},text[400];
    UINT type=GetDriveTypeW(root);
    if ((GetWindowsDirectoryW(windows,MAX_PATH) && Upper(windows[0])==letter) || (type!=DRIVE_REMOVABLE && type!=DRIVE_FIXED && type!=DRIVE_CDROM)) {
        Alert(L"This drive cannot be prepared for removal here: it is the Windows drive, a network drive, or not a local disk.",ERROR_INVALID_DRIVE); return;
    }
    wsprintfW(text,L"Preparing drive %c: for safe removal: Waymark closes its own views of it, then locks and dismounts it.",letter); Status(text);
    for (unsigned i=0;i<2;++i) { CancelPaneSizes(i); if (!app.panes[i].computer && Upper(app.panes[i].path[0])==letter) Navigate(i,ComputerLocation,true); }
    // Our own listing and size threads release their handles asynchronously: retry briefly while they finish.
    // The window is disabled meanwhile, so nobody opens the drive again while it is being locked.
    DWORD error=ERROR_ACCESS_DENIED; bool quit=false; EnableWindow(app.window,FALSE);
    for (int attempt=0;attempt<15 && error!=ERROR_SUCCESS && !quit;++attempt) {
        error=PrepareSafeRemoval(letter); if (error==ERROR_SUCCESS || (error!=ERROR_ACCESS_DENIED && error!=ERROR_SHARING_VIOLATION)) break;
        quit=!PumpFor(200);
    }
    if (IsWindow(app.window)) EnableWindow(app.window,TRUE);
    if (quit || !IsWindow(app.window)) return;
    if (error) { Alert(L"The drive could not be locked and dismounted. Close programs or windows using it (and run Waymark as administrator), then try again.",error); return; }
    wsprintfW(text,L"You can unplug drive %c: now.",letter); Status(text);
}
static void InspectAccess(){
    Pane& p=app.panes[app.active];int row=ListView_GetNextItem(p.list,-1,LVNI_SELECTED);auto entry=row>=0?GetEntry(p,row):nullptr;
    if(!entry || p.computer)return;auto path=Join(p.path,entry->name);if(!path)return;
    DWORD allowed=0;bool ok=QueryFileAccess(path,allowed);
    CopyText(entry->access,32,ok?L"":L"Unavailable");
    if(ok){if((allowed&FILE_GENERIC_READ)==FILE_GENERIC_READ)lstrcatW(entry->access,L"Read ");if((allowed&FILE_GENERIC_WRITE)==FILE_GENERIC_WRITE)lstrcatW(entry->access,L"Write ");if((allowed&FILE_GENERIC_EXECUTE)==FILE_GENERIC_EXECUTE)lstrcatW(entry->access,L"Execute ");if(allowed&DELETE)lstrcatW(entry->access,L"Delete");if(!entry->access[0])CopyText(entry->access,32,L"Restricted");}
    ListView_SetItemText(p.list,row,8,entry->access);Release(path);
    wchar_t text[512];wsprintfW(text,L"Current process token: %s\r\n\r\nH / R / S are Hidden, Read-only and System attributes. Access is evaluated from the item's Windows ACL when requested; it does not test file opening, share locks or privilege overrides.",entry->access);ViewText(L"Permissions - read only",text);
}
static void CopyPath() {
    Pane& p=app.panes[app.active]; int row=ListView_GetNextItem(p.list,-1,LVNI_SELECTED);
    auto entry=row>=0 ? GetEntry(p,row) : nullptr; auto path=entry ? (p.computer ? Duplicate(entry->name) : Join(p.path,entry->name)) : Duplicate(p.path);
    if (!path) return;
    SIZE_T bytes=(static_cast<SIZE_T>(Length(path))+1)*sizeof(wchar_t); HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    auto out=data ? static_cast<wchar_t*>(GlobalLock(data)) : nullptr;
    if (out) { CopyText(out,Length(path)+1,path); GlobalUnlock(data); }
    bool ok=out && OpenClipboard(app.window);
    if (ok) { ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data); CloseClipboard(); }
    if (!ok && data) GlobalFree(data);
    if (!ok) Alert(L"The path could not be copied. Another program may be using the clipboard; try again.",ERROR_CLIPBOARD_NOT_OPEN);
    else if (!app.job) { wchar_t text[300]=L"Path copied: "; lstrcpynW(text+Length(text),path,280); Status(text); }
    Release(path);
}
static void OpenSelectedTab() {
    Pane& p=app.panes[app.active];wchar_t* folder=nullptr;
    if(!p.unavailable && p.computer && ListView_GetSelectedCount(p.list)==1){
        auto entry=GetEntry(p,ListView_GetNextItem(p.list,-1,LVNI_SELECTED));if(entry)folder=Duplicate(entry->name);
    }else{
        auto files=SelectedPaths(app.active);
        if(files.count==1){DWORD attrs=GetFileAttributesW(files.paths[0]);if(attrs!=INVALID_FILE_ATTRIBUTES && (attrs&FILE_ATTRIBUTE_DIRECTORY))folder=Duplicate(files.paths[0]);}
        FreeShellPaths(files);
    }
    if(folder){NewTab(app.active,folder);Release(folder);}
    else Status(L"Select one folder or drive to open in a new tab.");
}
static ToolbarIcon ButtonIcon(UINT id);
// Menu items carry the command whose ribbon icon they show; WM_DRAWITEM paints it (HBMMENU_CALLBACK).
static void MenuIcon(HMENU menu,UINT item,bool byPosition,UINT icon) {
    MENUITEMINFOW info={sizeof(info)}; info.fMask=MIIM_BITMAP|MIIM_DATA; info.hbmpItem=HBMMENU_CALLBACK; info.dwItemData=icon;
    SetMenuItemInfoW(menu,item,byPosition,&info);
}
static void MenuCommand(HMENU menu,UINT id,const wchar_t* text,bool enabled=true,UINT icon=0) {
    AppendMenuW(menu,MF_STRING|(enabled ? 0 : MF_GRAYED),id,text); MenuIcon(menu,id,false,icon ? icon : id);
}
struct FileMenuState { bool computer,job,pair,folderSelected; unsigned selected,active; };
static HMENU BuildFileMenu(const FileMenuState& s) {
    HMENU menu=CreatePopupMenu(); const bool one=s.selected==1,any=s.selected>0,idle=!s.job;
    auto separator=[&]{AppendMenuW(menu,MF_SEPARATOR,0,nullptr);};
    if (s.computer) {
        MenuCommand(menu,ID_SHELL_OPEN,L"Open\tEnter",one);
        MenuCommand(menu,ID_OPEN_TAB,L"Open in new tab\tCtrl+Enter",one);
        separator();
        MenuCommand(menu,ID_COPY_PATH,L"Copy drive path",one);
        separator();
        MenuCommand(menu,ID_SAFE_REMOVE,L"Safely remove drive...",one && idle);
        MenuCommand(menu,ID_DISKMGMT,L"Disk Management");
        separator();
        MenuCommand(menu,ID_REFRESH,L"Refresh drives\tCtrl+R");
        MenuCommand(menu,ID_PROPERTIES,L"Windows properties\tAlt+Enter",one);
        return menu;
    }
    MenuCommand(menu,ID_SHELL_OPEN,L"Open\tEnter",any);
    if (one && !s.folderSelected) MenuCommand(menu,ID_OPEN_WITH,L"Open with...");
    MenuCommand(menu,ID_OPEN_TAB,L"Open in new tab\tCtrl+Enter",one && s.folderSelected);
    separator();
    MenuCommand(menu,ID_COMPRESS,L"Compress...",any && idle);
    MenuCommand(menu,ID_DECOMPRESS,L"Decompress...",one && !s.folderSelected && idle);
    separator();
    MenuCommand(menu,ID_SHELL_COPY,L"Copy\tCtrl+C",any);
    MenuCommand(menu,ID_CUT,L"Cut\tCtrl+X",any && idle);
    MenuCommand(menu,ID_SHELL_PASTE,L"Paste here\tCtrl+V",idle);
    if (one && s.folderSelected) MenuCommand(menu,ID_PASTE_INTO,L"Paste into this folder",idle,ID_SHELL_PASTE); // like Explorer's Paste on a folder
    MenuCommand(menu,ID_COPY_ACTIVE,s.active==0 ? L"Copy to pane B\tF5" : L"Copy to pane A\tF5",any && idle && s.pair,s.active==0 ? ID_COPY_RIGHT : ID_COPY_LEFT);
    separator();
    MenuCommand(menu,ID_RENAME,L"Rename\tF2",any && idle);
    MenuCommand(menu,ID_NEW_FOLDER,L"New folder\tF7",idle);
    MenuCommand(menu,ID_DELETE,L"Delete\tDelete",any && idle);
    separator();
    HMENU inspect=CreatePopupMenu();
    MenuCommand(inspect,ID_SEARCH,L"Search this folder...\tCtrl+Shift+F",idle);
    MenuCommand(inspect,ID_COMPARE,L"Compare with other pane...",idle);
    MenuCommand(inspect,ID_CHECKSUMS,L"Checksum list...",idle);
    AppendMenuW(inspect,MF_SEPARATOR,0,nullptr);
    MenuCommand(inspect,ID_STREAMS,L"Data streams...",one && idle);
    MenuCommand(inspect,ID_ACCESS,L"Permissions...",one);
    MenuCommand(inspect,ID_SHADOWS,L"Shadow copies...",idle);
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(inspect),L"Inspect"); MenuIcon(menu,static_cast<UINT>(GetMenuItemCount(menu)-1),true,ID_SEARCH);
    MenuCommand(menu,ID_COPY_PATH,L"Copy path");
    MenuCommand(menu,ID_ADD_FAVORITE,L"Add folder to favorites\tCtrl+D");
    separator();
    MenuCommand(menu,ID_EXPLORER,L"Open in Explorer");
    MenuCommand(menu,ID_REFRESH,L"Refresh\tCtrl+R");
    MenuCommand(menu,ID_PROPERTIES,L"Windows properties\tAlt+Enter");
    return menu;
}
static HMENU BuildSupportMenu() {
    HMENU menu=CreatePopupMenu(); MenuCommand(menu,ID_OPEN_TOOLKIT,L"Waymark Home"); MenuCommand(menu,ID_FAVORITES,L"Favorites"); return menu;
}
static HMENU BuildTabMenu(bool idle,bool closable) {
    HMENU menu=CreatePopupMenu();
    MenuCommand(menu,ID_NEW_TAB,L"New tab\tCtrl+T",idle);
    MenuCommand(menu,ID_DUP_TAB,L"Duplicate tab\tCtrl+Shift+T",idle);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    MenuCommand(menu,ID_CLOSE_TAB,L"Close tab\tCtrl+W",closable);
    return menu;
}
// keep: a screen rectangle the menu must not cover (the selected row), or null
static void TrackCommandMenu(HMENU menu,POINT screen,const RECT* keep=nullptr) {
    TPMPARAMS avoid={sizeof(avoid)}; if (keep) avoid.rcExclude=*keep;
    UINT id=static_cast<UINT>(TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_VERTICAL,screen.x,screen.y,app.window,keep ? &avoid : nullptr));
    DestroyMenu(menu); if (id) SendMessageW(app.window,WM_COMMAND,id,0);
}
static void FileContextMenu(unsigned index,POINT screen,const RECT* keep=nullptr) {
    SetActivePane(index); Pane& p=app.panes[index];
    FileMenuState s={}; s.computer=p.computer; s.job=app.job!=nullptr; s.active=index;
    s.selected=p.unavailable || listingRuns[index] ? 0u : static_cast<unsigned>(ListView_GetSelectedCount(p.list));
    if (s.selected==1) { auto e=GetEntry(p,ListView_GetNextItem(p.list,-1,LVNI_SELECTED)); s.folderSelected=e && (e->attributes&FILE_ATTRIBUTE_DIRECTORY); }
    s.pair=!app.panes[0].computer && !app.panes[1].computer && !app.panes[0].unavailable && !app.panes[1].unavailable && !listingRuns[0] && !listingRuns[1];
    TrackCommandMenu(BuildFileMenu(s),screen,keep);
}

// Delete (0.9.2): on a local fixed drive the items go to the Recycle Bin without a question; Windows itself warns when an item is
// too big for it. Shift+Delete, and drives without a Recycle Bin (USB sticks, network shares, Waymark PE), ask once in a short
// confirmation that names the items, then Waymark's permanent delete runs in a small progress window (links are not followed).
static bool deleteConfirmed=false;
static bool InWindowsPe() { HKEY key=nullptr; const bool pe=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS; if (key) RegCloseKey(key); return pe; }
static void RunTool(ToolMode mode);
static void DeleteSelection(bool permanent) {
    if (app.job || app.closing || !IsWindowEnabled(app.window) || !RequireFolder(app.active)) return;
    auto files=SelectedPaths(app.active);
    if (!files.count) { FreeShellPaths(files); Status(L"Select the files or folders to delete first."); return; }
    bool recycle=!permanent && !InWindowsPe();
    for (unsigned i=0;i<files.count && recycle;++i) { const wchar_t* p=files.paths[i]; wchar_t root[4]={p[0],L':',L'\\',0}; recycle=p[0] && p[1]==L':' && GetDriveTypeW(root)==DRIVE_FIXED; }
    if (recycle) {
        std::wstring list; for (unsigned i=0;i<files.count;++i) { list+=files.paths[i]; list.push_back(0); } list.push_back(0);
        SHFILEOPSTRUCTW op={}; op.hwnd=app.window; op.wFunc=FO_DELETE; op.pFrom=list.c_str(); op.fFlags=FOF_ALLOWUNDO|FOF_WANTNUKEWARNING;
        const int result=SHFileOperationW(&op); const unsigned count=files.count; FreeShellPaths(files); RefreshAll();
        wchar_t text[200]; if (!result && !op.fAnyOperationsAborted) wsprintfW(text,count==1?L"1 item moved to the Recycle Bin. Restore it from there if needed.":L"%u items moved to the Recycle Bin. Restore them from there if needed.",count);
        else if (op.fAnyOperationsAborted) lstrcpyW(text,L"Delete cancelled. Items already moved are in the Recycle Bin.");
        else wsprintfW(text,L"Delete did not finish (Windows error %d). Items already moved are in the Recycle Bin.",result);
        Status(text); return;
    }
    std::wstring names; for (unsigned i=0;i<files.count && i<5;++i) { names+=L"\n   "; names+=Leaf(files.paths[i]); }
    if (files.count>5) names+=L"\n   and "+std::to_wstring(files.count-5)+L" more";
    const std::wstring question=(files.count==1?std::wstring(L"Permanently delete this item?"):L"Permanently delete these "+std::to_wstring(files.count)+L" items?")+names+L"\n\nThere is no Recycle Bin here, so this cannot be undone.";
    FreeShellPaths(files);
    if (UiAsk(app.window,question.c_str(),L"Delete permanently",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
    deleteConfirmed=true; RunTool(ToolMode::Delete); deleteConfirmed=false;
}
static void RunTool(ToolMode mode) {
    if (app.job || app.closing || !IsWindowEnabled(app.window)) return;
    if ((mode==ToolMode::Delete || mode==ToolMode::Streams || mode==ToolMode::Search || mode==ToolMode::Compare || mode==ToolMode::Checksums) && !RequireFolder(app.active)) return;
    auto files=SelectedPaths(app.active);
    if ((mode==ToolMode::Delete && !files.count) || (mode==ToolMode::Streams && files.count!=1)) {
        FreeShellPaths(files); Status(SelectionHint(ListView_GetSelectedCount(app.panes[app.active].list),L"Select items to delete, or exactly one item to inspect streams.")); return;
    }
    for (unsigned i=0;i<2;++i) CancelPaneSizes(i);
    // A checksum list is for the one selected folder, or else the open folder.
    const bool folderSelected=mode==ToolMode::Checksums && files.count==1 && (GetFileAttributesW(files.paths[0])&(FILE_ATTRIBUTE_DIRECTORY|0x80000000u))==FILE_ATTRIBUTE_DIRECTORY;
    auto action=ShowToolkit(app.window,mode,mode==ToolMode::Streams || folderSelected ? files.paths[0] : app.panes[app.active].path,app.panes[1-app.active].path,&files,mode==ToolMode::Delete && deleteConfirmed);
    FreeShellPaths(files);
    bool navigating=action.navigate!=nullptr;
    if (navigating) NewTab(app.active,action.navigate);
    else if (action.copyJob) {
        auto job=action.copyJob; action.copyJob=nullptr;
        job->window=app.window;
        job->verify=SendMessageW(app.verify,BM_GETCHECK,0,0)==BST_CHECKED;
        LaunchJob(job);
    }
    else if (action.files.count) ImportFiles(action.files,action.destination);
    else if (action.historyId) {
        auto job=RepeatCompletedJob(action.historyId);
        if (job) { job->window=app.window; LaunchJob(job); } else Alert(L"This job could not be repeated.",GetLastError());
    }
    FreeToolAction(action);
    if (!app.job && !navigating) RefreshAll();
}

static void RetryFailures() {
    if (app.job || !app.failed) return;
    auto j=PrepareFailureRetry(app.failed,SendMessageW(app.verify,BM_GETCHECK,0,0)==BST_CHECKED);
    if(!j){Alert(L"Could not prepare every queued retry.",GetLastError());return;}j->window=app.window;
    LaunchJob(j);
}
// File categories for category-filtered copies.
static const wchar_t* const categoryNames[]={L"All files",L"Documents and spreadsheets",L"Photos and images",L"Audio",L"Video",L"Mail, contacts and calendars",L"Accounting and tax files",L"Archives and disk images"};
static const wchar_t* const categoryPatterns[]={nullptr,
    L"*.csv;*.doc;*.docm;*.docx;*.key;*.md;*.numbers;*.odp;*.ods;*.odt;*.pages;*.pdf;*.ppt;*.pptm;*.pptx;*.rtf;*.txt;*.xls;*.xlsm;*.xlsx;*.xps",
    L"*.arw;*.avif;*.bmp;*.cr2;*.cr3;*.dng;*.gif;*.heic;*.heif;*.jpeg;*.jpg;*.nef;*.png;*.psd;*.raw;*.svg;*.tif;*.tiff;*.webp",
    L"*.aac;*.aiff;*.flac;*.m4a;*.mid;*.mp3;*.ogg;*.opus;*.wav;*.wma",
    L"*.3gp;*.avi;*.flv;*.m4v;*.mkv;*.mov;*.mp4;*.mpeg;*.mpg;*.mts;*.webm;*.wmv",
    L"*.eml;*.ics;*.mbox;*.msg;*.ost;*.pst;*.vcf",
    L"*.iif;*.mny;*.qbb;*.qbw;*.qdf;*.qfx;*.qif;*.tax",
    L"*.7z;*.bz2;*.cab;*.dmg;*.gz;*.img;*.iso;*.rar;*.tar;*.vhd;*.vhdx;*.wim;*.xz;*.zip"};
static const ConflictChoice policyChoices[]={ConflictChoice::SkipAll,ConflictChoice::OverwriteAll,ConflictChoice::SkipAll,ConflictChoice::KeepBoth,ConflictChoice::UpdateNewer,ConflictChoice::RenameOld};
struct TransferReviewState {
    Job* job; const wchar_t* text; HWND details,policy,label,verify,hint,start,cancel,categoryLabel,category;
    bool done,accepted;
};
static void LayoutTransferReview(HWND h,TransferReviewState& state) {
    RECT r; GetClientRect(h,&r); int m=Scale(16),width=r.right-2*m,height=r.bottom;
    MoveWindow(state.details,m,m,width,height-Scale(258),TRUE);
    MoveWindow(state.categoryLabel,m,height-Scale(234),Scale(110),Scale(22),TRUE);
    MoveWindow(state.category,m+Scale(116),height-Scale(238),width-Scale(116),Scale(240),TRUE);
    MoveWindow(state.label,m,height-Scale(170),width,Scale(22),TRUE);
    MoveWindow(state.policy,m,height-Scale(145),width,Scale(180),TRUE);
    MoveWindow(state.verify,m,height-Scale(107),width,Scale(26),TRUE);
    MoveWindow(state.hint,m,height-Scale(76),width,Scale(27),TRUE);
    MoveWindow(state.start,r.right-Scale(248),height-Scale(42),Scale(112),Scale(28),TRUE);
    MoveWindow(state.cancel,r.right-Scale(128),height-Scale(42),Scale(112),Scale(28),TRUE);
}
static void UpdateReviewHint(TransferReviewState& state) {
    int selected=static_cast<int>(SendMessageW(state.policy,CB_GETCURSEL,0,0));
    const wchar_t* notes[]={L"Ask on the first conflict, then apply your answer to this transfer.",
        L"Overwrite replaces existing destination files. Review the destination carefully.",
        L"Skip existing destination files; source files are kept for skipped moves.",
        L"Keep existing files and save incoming files with numbered names.",
        L"Replace an existing file only when the incoming file is newer; otherwise keep it.",
        L"Rename each existing file to name.old, then copy the incoming file."};
    SetWindowTextW(state.hint,selected>=0 && selected<6 ? notes[selected] : L"Choose how to handle existing files.");
}
static LRESULT CALLBACK TransferReviewProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto state=reinterpret_cast<TransferReviewState*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        state=static_cast<TransferReviewState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int id) {
            HWND child=CreateWindowW(type,text,WS_CHILD|WS_VISIBLE|style,0,0,1,1,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),app.instance,nullptr);
            SetFont(child); return child;
        };
        state->details=control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,10);
        SendMessageW(state->details,EM_SETLIMITTEXT,PATH_LIMIT*2+2400,0); SetWindowTextW(state->details,state->text);
        state->label=control(L"STATIC",L"If a destination file already exists:",SS_LEFT,0);
        state->policy=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,11);
        const wchar_t* choices[]={L"Ask at the first conflict",L"Overwrite existing files",L"Skip existing files",L"Keep both (number incoming files)",L"Update: overwrite only if newer",L"Rename existing files to .old"};
        for (auto choice:choices) SendMessageW(state->policy,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(choice));
        Job* j=state->job;
        int selected=j->askOnConflict ? 0 : j->replace ? 1 : j->conflictChoice==ConflictChoice::KeepBoth ? 3 : j->conflictChoice==ConflictChoice::UpdateNewer ? 4 : j->conflictChoice==ConflictChoice::RenameOld ? 5 : 2;
        SendMessageW(state->policy,CB_SETCURSEL,static_cast<WPARAM>(selected),0);
        state->verify=control(L"BUTTON",j->moving ? L"Verify copied data (required for Cut / Paste moves)" : L"Verify copied data",WS_TABSTOP|BS_AUTOCHECKBOX,12);
        SendMessageW(state->verify,BM_SETCHECK,j->verify || j->moving || j->recoveryCopy ? BST_CHECKED : BST_UNCHECKED,0); EnableWindow(state->verify,!j->moving && !j->recoveryCopy);
        state->hint=control(L"STATIC",L"",SS_LEFT|SS_ENDELLIPSIS,0); SetFont(state->hint,app.small);
        state->categoryLabel=control(L"STATIC",L"Copy only:",SS_LEFT,0);
        state->category=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,13);
        for (auto name:categoryNames) SendMessageW(state->category,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        unsigned category=0;
        for (unsigned i=1;i<sizeof(categoryPatterns)/sizeof(categoryPatterns[0]);++i)
            if (Equal(j->filter,categoryPatterns[i])) { category=i; break; }
        SendMessageW(state->category,CB_SETCURSEL,category,0);
        state->start=control(L"BUTTON",j->moving ? L"Start move" : L"Start copy",WS_TABSTOP,IDOK);
        state->cancel=control(L"BUTTON",L"Cancel",WS_TABSTOP|BS_DEFPUSHBUTTON,IDCANCEL);
        if (!state->details || !state->label || !state->policy || !state->verify || !state->hint || !state->start || !state->cancel || !state->categoryLabel || !state->category) return -1;
        UpdateReviewHint(*state); LayoutTransferReview(h,*state); SetTimer(h,1,200,nullptr);
        return 0;
    }
    if (message==WM_SIZE) { LayoutTransferReview(h,*state); return 0; }
    if (message==WM_GETMINMAXINFO) {
        auto size=reinterpret_cast<MINMAXINFO*>(l); size->ptMinTrackSize={Scale(460),Scale(390)}; return 0;
    }
    if (message==WM_CTLCOLORSTATIC || message==WM_CTLCOLOREDIT || message==WM_CTLCOLORBTN) {
        SetTextColor(reinterpret_cast<HDC>(w),INK); SetBkColor(reinterpret_cast<HDC>(w),SURFACE);
        return reinterpret_cast<LRESULT>(app.white);
    }
    if (message==WM_TIMER && state->job->canceled) { state->done=true; DestroyWindow(h); return 0; }
    if (message==WM_COMMAND) {
        int id=LOWORD(w);
        if (id==11 && HIWORD(w)==CBN_SELCHANGE) { UpdateReviewHint(*state); return 0; }
        if (id==13 && HIWORD(w)==CBN_SELCHANGE) { int c=static_cast<int>(SendMessageW(state->category,CB_GETCURSEL,0,0)); SetWindowTextW(state->hint,c>0 ? L"Only matching files are copied; the counts above include every file. Folders are still created." : L"Every file is copied."); return 0; }
        if (id==IDOK) {
            if (!state->job->canceled) {
                int choice=static_cast<int>(SendMessageW(state->policy,CB_GETCURSEL,0,0));
                int category=static_cast<int>(SendMessageW(state->category,CB_GETCURSEL,0,0));
                if (choice<0 || choice>5 || category<0 || category>7) return 0;
                Job* j=state->job; j->askOnConflict=choice==0; j->replace=choice==1;
                j->conflictChoice=policyChoices[choice]; j->filter=categoryPatterns[category];
                j->verify=j->moving || j->recoveryCopy || SendMessageW(state->verify,BM_GETCHECK,0,0)==BST_CHECKED;
                state->accepted=true;
            }
            state->done=true; DestroyWindow(h); return 0;
        }
        if (id==IDCANCEL) { state->done=true; DestroyWindow(h); return 0; }
    }
    if (message==WM_CLOSE) { state->done=true; DestroyWindow(h); return 0; }
    return DefWindowProcW(h,message,w,l);
}
static bool ShowTransferReview(Job* job,const wchar_t* text) {
    TransferReviewState state={}; state.job=job; state.text=text;
    RECT owner,work; GetWindowRect(app.window,&owner);
    if (!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)) work=owner;
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME;
    RECT size={0,0,Scale(720),Scale(510)}; AdjustWindowRectEx(&size,style,FALSE,WS_EX_DLGMODALFRAME);
    int width=size.right-size.left,height=size.bottom-size.top;
    if (width>work.right-work.left-Scale(16)) width=work.right-work.left-Scale(16);
    if (height>work.bottom-work.top-Scale(16)) height=work.bottom-work.top-Scale(16);
    int x=owner.left+(owner.right-owner.left-width)/2,y=owner.top+(owner.bottom-owner.top-height)/2;
    if (x<work.left) x=work.left;
    if (x+width>work.right) x=work.right-width;
    if (y<work.top) y=work.top;
    if (y+height>work.bottom) y=work.bottom-height;
    EnableWindow(app.window,FALSE);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkTransferReview",job->moving ? L"Waymark - Review Move" : L"Waymark - Review Transfer",style,
        x,y,width,height,app.window,nullptr,app.instance,&state);
    if (dialog) {
        ShowWindow(dialog,SW_SHOW); SetFocus(state.cancel); MSG msg={};
        while (!state.done) {
            int result=GetMessageW(&msg,nullptr,0,0);
            if (result<=0) { if (!result) PostQuitMessage(static_cast<int>(msg.wParam)); break; }
            if (!RouteSystemOverviewMessage(msg) && !IsDialogMessageW(dialog,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
        if (IsWindow(dialog)) DestroyWindow(dialog);
    }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window);
    return state.accepted && !job->canceled;
}
static void ReviewJob(Job* j) {
    auto text=static_cast<wchar_t*>(Allocate((PATH_LIMIT*2+2400)*sizeof(wchar_t)));
    if (!text) { j->reviewAccepted=false; return; }
    wchar_t files[32],folders[32],size[48],collisions[32],skipped[32],errors[32],line[640];
    Number(files,32,j->plannedFiles); Number(folders,32,j->plannedDirectories); SizeText(size,48,j->plannedBytes);
    Number(collisions,32,j->collisions); Number(skipped,32,j->scanSkipped); Number(errors,32,j->scanErrors);
    CopyText(text,PATH_LIMIT*2+2400,L"From: "); lstrcatW(text,j->sourceLabel);
    lstrcatW(text,L"\r\nTo: "); lstrcatW(text,j->destinationLabel);
    wsprintfW(line,L"\r\n\r\n%s files / %s folders\r\nEstimated primary-file data: %s\r\nExisting-file collisions: %s\r\nLinks or encrypted items to skip: %s\r\nScan problems: %s",files,folders,size,collisions,skipped,errors);
    lstrcatW(text,line);
    if(j->listingIncomplete)lstrcatW(text,L"\r\n\r\nSource selection came from an incomplete listing. Only explicitly selected displayed items are queued; unseen siblings are not included. Selected directories are traversed separately by this preflight.");
    ULARGE_INTEGER available={};
    auto parent=j->first ? Duplicate(j->first->destination) : nullptr;
    if (parent) *const_cast<wchar_t*>(Leaf(parent))=0;
    bool spaceKnown=!j->isRetry && parent && GetDiskFreeSpaceExW(parent,&available,nullptr,nullptr);
    Release(parent);
    if (spaceKnown) {
        wchar_t free[48]; SizeText(free,48,available.QuadPart); lstrcatW(text,L"\r\nAvailable at destination: "); lstrcatW(text,free);
        if (j->plannedBytes>available.QuadPart) lstrcatW(text,L"\r\nWARNING: source data exceeds available space. Skipping collisions may reduce the amount copied.");
    } else lstrcatW(text,j->isRetry ? L"\r\nRetry uses original destinations, possibly on several volumes; free space is not aggregated." : L"\r\nDestination free space could not be checked.");
    lstrcatW(text,L"\r\n\r\nCounts are estimates. Files can change after this scan. Named streams, allocation overhead, and directory metadata are not included in the size estimate. Copy jobs leave source files untouched; MOVE jobs remove only successfully verified sources.");
    if (j->oversized) { wchar_t big[32]; Number(big,32,j->oversized); lstrcatW(text,L"\r\n\r\nWARNING: "); lstrcatW(text,big); lstrcatW(text,L" file(s) are 4 GB or larger, but the destination drive uses FAT32, which cannot store them. They will fail. Use an NTFS or exFAT drive for these files."); }
    if (j->scanErrors) lstrcatW(text,L"\r\nSome paths could not be inspected or have incompatible destination objects. Those items may fail during copying.");
    if (j->moving) lstrcatW(text,L"\r\n\r\nMOVE: each source file is removed permanently only after its destination commits, then all bytes/streams are reverified under stable handles. Skipped/failed sources remain. Cancel cannot restore sources already moved. Empty source folders are removed only if all their contents moved. On the same drive, files are moved by renaming them in place; nothing is copied.");
    j->reviewAccepted=ShowTransferReview(j,text);
    Release(text);
}

struct InputState { const wchar_t* title; const wchar_t* initial; wchar_t result[260]; HWND edit; bool done,accepted; };
static LRESULT CALLBACK InputProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto state=reinterpret_cast<InputState*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        state=static_cast<InputState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        HWND label=CreateWindowW(L"STATIC",L"Name",WS_CHILD|WS_VISIBLE,Scale(20),Scale(18),Scale(360),Scale(22),h,nullptr,app.instance,nullptr); SetFont(label);
        state->edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",state->initial,WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,Scale(20),Scale(44),Scale(380),Scale(30),h,reinterpret_cast<HMENU>(10),app.instance,nullptr);
        SetFont(state->edit); SendMessageW(state->edit,EM_SETLIMITTEXT,255,0);
        HWND ok=CreateWindowW(L"BUTTON",L"Save",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,Scale(214),Scale(94),Scale(90),Scale(30),h,reinterpret_cast<HMENU>(IDOK),app.instance,nullptr); SetFont(ok);
        HWND cancel=CreateWindowW(L"BUTTON",L"Cancel",WS_CHILD|WS_VISIBLE|WS_TABSTOP,Scale(312),Scale(94),Scale(88),Scale(30),h,reinterpret_cast<HMENU>(IDCANCEL),app.instance,nullptr); SetFont(cancel);
        SetFocus(state->edit); SendMessageW(state->edit,EM_SETSEL,0,-1); return 0;
    }
    if (message==WM_COMMAND) {
        if (LOWORD(w)==IDOK) {
            GetWindowTextW(state->edit,state->result,260);
            if (!IsSafeName(state->result)) { UiAsk(h,L"Enter a valid file or folder name, without a path or reserved Windows name.",L"Check the name",MB_OK|MB_ICONWARNING); return 0; }
            state->accepted=true; state->done=true; DestroyWindow(h); return 0;
        }
        if (LOWORD(w)==IDCANCEL) { state->done=true; DestroyWindow(h); return 0; }
    }
    if (message==WM_CLOSE) { state->done=true; DestroyWindow(h); return 0; }
    return DefWindowProcW(h,message,w,l);
}
static bool AskName(const wchar_t* title,const wchar_t* initial,wchar_t* result) {
    InputState state={}; state.title=title; state.initial=initial;
    RECT main; GetWindowRect(app.window,&main);
    EnableWindow(app.window,FALSE);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkNameDialog",title,WS_CAPTION|WS_SYSMENU|WS_POPUP|WS_VISIBLE,
        main.left+(main.right-main.left-Scale(436))/2,main.top+(main.bottom-main.top-Scale(184))/2,Scale(436),Scale(184),app.window,nullptr,app.instance,&state);
    if (!dialog) { EnableWindow(app.window,TRUE); return false; }
    MSG msg={};
    while (!state.done && GetMessageW(&msg,nullptr,0,0)>0) {
        if (!RouteSystemOverviewMessage(msg) && !IsDialogMessageW(dialog,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window);
    if (state.accepted) CopyText(result,260,state.result);
    return state.accepted;
}
static LRESULT CALLBACK ConflictProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto request=reinterpret_cast<ConflictRequest*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        request=static_cast<ConflictRequest*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(request));
    }
    if (!request) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        HWND label=CreateWindowW(L"STATIC",L"A destination file already exists. Apply one answer to the rest of this job.",WS_CHILD|WS_VISIBLE|SS_NOPREFIX,Scale(18),Scale(18),Scale(600),Scale(36),h,nullptr,app.instance,nullptr); SetFont(label,app.bold);
        wchar_t name[360]=L"File: "; lstrcpynW(name+6,Leaf(request->source),354);
        label=CreateWindowW(L"STATIC",name,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_ENDELLIPSIS,Scale(18),Scale(59),Scale(600),Scale(25),h,nullptr,app.instance,nullptr); SetFont(label);
        wchar_t source[768]=L"From: ",destination[768]=L"To: ";
        lstrcpynW(source+6,request->source,762); lstrcpynW(destination+4,request->destination,764);
        label=CreateWindowW(L"STATIC",source,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_PATHELLIPSIS,Scale(18),Scale(90),Scale(600),Scale(25),h,nullptr,app.instance,nullptr); SetFont(label,app.small);
        label=CreateWindowW(L"STATIC",destination,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_PATHELLIPSIS,Scale(18),Scale(119),Scale(600),Scale(25),h,nullptr,app.instance,nullptr); SetFont(label,app.small);
        const wchar_t* captions[]={L"Overwrite all",L"Skip all",L"Keep both",L"Cancel job"};
        for (int i=0;i<4;++i) {
            HWND button=CreateWindowW(L"BUTTON",captions[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|(i==1 ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),Scale(18+i*151),Scale(166),Scale(141),Scale(32),h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(400+i)),app.instance,nullptr);
            SetFont(button); if (i==1) SetFocus(button);
        }
        return 0;
    }
    if (message==WM_COMMAND) {
        int id=LOWORD(w);
        if (id>=400 && id<=403) {
            const ConflictChoice choices[]={ConflictChoice::OverwriteAll,ConflictChoice::SkipAll,ConflictChoice::KeepBoth,ConflictChoice::Cancel};
            request->choice=choices[id-400]; request->done=true; DestroyWindow(h); return 0;
        }
        if (id==IDCANCEL) { request->choice=ConflictChoice::Cancel; request->done=true; DestroyWindow(h); return 0; }
        if (id==IDOK) { request->choice=ConflictChoice::SkipAll; request->done=true; DestroyWindow(h); return 0; }
    }
    if (message==WM_CLOSE) { request->choice=ConflictChoice::Cancel; request->done=true; DestroyWindow(h); return 0; }
    return DefWindowProcW(h,message,w,l);
}
static void AskConflict(ConflictRequest* request) {
    RECT main; GetWindowRect(app.window,&main); EnableWindow(app.window,FALSE);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkConflictDialog",L"Waymark - File Conflict",WS_CAPTION|WS_SYSMENU|WS_POPUP|WS_VISIBLE,
        main.left+(main.right-main.left-Scale(658))/2,main.top+(main.bottom-main.top-Scale(251))/2,Scale(658),Scale(251),app.window,nullptr,app.instance,request);
    if (!dialog) request->choice=ConflictChoice::Cancel;
    else {
        MSG message={};
        while (!request->done && GetMessageW(&message,nullptr,0,0)>0) {
            if(RouteSystemOverviewMessage(message))continue;
            if ((message.hwnd==dialog || IsChild(dialog,message.hwnd)) && message.message==WM_KEYDOWN && message.wParam==VK_RETURN) {
                int id=GetDlgCtrlID(GetFocus());
                SendMessageW(dialog,WM_COMMAND,static_cast<WPARAM>(id>=400 && id<=403 ? id : 401),0);
            } else if (!IsDialogMessageW(dialog,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
        }
    }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window);
}
static void NewFolder() {
    if (app.job) return;
    if (!RequireFolder(app.active)) return;
    wchar_t name[260]={}; if (!AskName(L"Waymark - New Folder",L"New folder",name)) return;
    wchar_t* root=CanonicalDirectory(app.panes[app.active].path);
    wchar_t* path=root ? Join(root,name) : nullptr;
    if (!path || !CreateDirectoryW(path,nullptr)) Alert(L"The folder could not be created.",GetLastError());
    Release(path); Release(root); RefreshAll();
}
// Multi-rename (Rename with several items selected): a pattern, find / replace and a counter, previewed live. Rename stays
// disabled while any new name is invalid or clashes. The last batch can be undone from the Tools menu.
struct RenameState { std::vector<std::wstring> names,others; std::vector<rename_pattern::Planned> plan; HWND pattern,find,replace,start,list,ok,note,cancel,labels[4]; RECT frames[4]; unsigned dpi; HFONT font,bold,smallFont; bool done,accepted; }; // frames: the painted field frames
static struct { wchar_t* directory; std::wstring shown; std::vector<std::wstring> from,to; std::vector<ReviewedRename> reviewed; } lastRename; // shown: the folder as the pane showed it (directory is the \\?\Volume{...} form)
static void ClearRenameReview(std::vector<ReviewedRename>& reviewed){for(auto& item:reviewed)FreeReviewedRename(item);reviewed.clear();}
static int RenameScale(const RenameState* s,int n) { return MulDiv(n,static_cast<int>(s->dpi),96); }
static void RenameFonts(HWND h,RenameState* s) {
    HFONT old[]={s->font,s->bold,s->smallFont};
    s->font=UiMakeFont(UiRole::Body,s->dpi); s->bold=UiMakeFont(UiRole::Strong,s->dpi); s->smallFont=UiMakeFont(UiRole::Caption,s->dpi);
    for (HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(child==s->note ? s->smallFont : s->font),TRUE);
    for (auto font:old) if (font) DeleteObject(font);
}
static void LayoutRename(HWND h,RenameState* s) {
    RECT client={}; GetClientRect(h,&client); int width=MulDiv(client.right,96,static_cast<int>(s->dpi)),height=MulDiv(client.bottom,96,static_cast<int>(s->dpi));
    auto place=[&](HWND child,int x,int y,int w,int size) { MoveWindow(child,RenameScale(s,x),RenameScale(s,y),RenameScale(s,w),RenameScale(s,size),TRUE); };
    const int half=(width-60)/2;
    const int xs[]={20,width-160,20,40+half},ys[]={16,16,78,78},widths[]={width-200,140,half,half};
    HWND edits[]={s->pattern,s->start,s->find,s->replace};
    for (unsigned i=0;i<4;++i) {
        place(s->labels[i],xs[i],ys[i],widths[i],22);
        s->frames[i]={RenameScale(s,xs[i]),RenameScale(s,ys[i]+24),RenameScale(s,xs[i]+widths[i]),RenameScale(s,ys[i]+52)};
        if (app.highContrast) place(edits[i],xs[i],ys[i]+24,widths[i],28);
        else place(edits[i],xs[i]+9,ys[i]+29,widths[i]-18,18);
    }
    place(s->note,20,140,width-40,22); place(s->list,20,166,width-40,height-236);
    place(s->ok,width-210,height-46,90,32); place(s->cancel,width-110,height-46,90,32);
    RECT inside={}; GetClientRect(s->list,&inside); int available=inside.right-RenameScale(s,20); if (available<0) available=0;
    ListView_SetColumnWidth(s->list,0,available*36/100); ListView_SetColumnWidth(s->list,1,available*36/100); ListView_SetColumnWidth(s->list,2,available-2*(available*36/100));
    InvalidateRect(h,nullptr,FALSE);
}
static void FitRename(HWND h,RenameState* s,RECT proposed) {
    MONITORINFO monitor={sizeof(monitor)}; RECT work=proposed;
    if (GetMonitorInfoW(MonitorFromRect(&proposed,MONITOR_DEFAULTTONEAREST),&monitor)) work=monitor.rcWork;
    const int margin=RenameScale(s,8),maxWidth=work.right-work.left-2*margin,maxHeight=work.bottom-work.top-2*margin;
    int width=proposed.right-proposed.left,height=proposed.bottom-proposed.top;
    if (width>maxWidth) width=maxWidth; if (height>maxHeight) height=maxHeight;
    if (proposed.left<work.left+margin) proposed.left=work.left+margin;
    if (proposed.top<work.top+margin) proposed.top=work.top+margin;
    if (proposed.left+width>work.right-margin) proposed.left=work.right-margin-width;
    if (proposed.top+height>work.bottom-margin) proposed.top=work.bottom-margin-height;
    SetWindowPos(h,nullptr,proposed.left,proposed.top,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
}
static void PreviewRename(RenameState* s) {
    wchar_t pattern[260]={},find[260]={},replace[260]={},start[16]={};
    GetWindowTextW(s->pattern,pattern,260); GetWindowTextW(s->find,find,260); GetWindowTextW(s->replace,replace,260); GetWindowTextW(s->start,start,16);
    s->plan=rename_pattern::plan(s->names,s->others,pattern,find,replace,static_cast<unsigned>(_wtoi(start)),IsSafeName);
    SendMessageW(s->list,WM_SETREDRAW,FALSE,0); ListView_DeleteAllItems(s->list); unsigned problems=0;
    for (size_t i=0;i<s->plan.size();++i) {
        LVITEMW item={}; item.mask=LVIF_TEXT; item.iItem=static_cast<int>(i); item.pszText=const_cast<wchar_t*>(s->plan[i].from.c_str());
        int row=ListView_InsertItem(s->list,&item);
        ListView_SetItemText(s->list,row,1,const_cast<wchar_t*>(s->plan[i].to.c_str()));
        ListView_SetItemText(s->list,row,2,const_cast<wchar_t*>(s->plan[i].problem ? s->plan[i].problem : L""));
        problems+=s->plan[i].problem!=nullptr;
    }
    SendMessageW(s->list,WM_SETREDRAW,TRUE,0); EnableWindow(s->ok,rename_pattern::ready(s->plan));
    wchar_t note[200]; if (problems) wsprintfW(note,L"%u new name(s) need attention before you can rename.",problems);
    else lstrcpynW(note,L"[N] name, [E] extension, [C] counter ([C3] gives 001). Nothing is renamed until you choose Rename.",200);
    SetWindowTextW(s->note,note);
}
static LRESULT CALLBACK RenameProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto s=reinterpret_cast<RenameState*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) { s=static_cast<RenameState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); s->dpi=app.dpi; SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s)); }
    if (!s) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        struct Field { const wchar_t* label; const wchar_t* text; int x,y,width; HWND* edit; } fields[]={
            {L"New name",L"[N].[E]",20,16,520,&s->pattern},{L"Counter starts at",L"1",560,16,140,&s->start},
            {L"Find",L"",20,78,330,&s->find},{L"Replace with",L"",370,78,330,&s->replace}};
        int id=10; const bool flat=!app.highContrast; // flat fields on a white card, as in the tool windows
        if (flat) CanvasFrame(h);
        for (auto& f:fields) {
            HWND label=CreateWindowW(L"STATIC",f.label,WS_CHILD|WS_VISIBLE|SS_NOPREFIX,Scale(f.x),Scale(f.y),Scale(f.width),Scale(22),h,nullptr,app.instance,nullptr); SetFont(label); s->labels[id-10]=label;
            RECT frame={Scale(f.x),Scale(f.y+24),Scale(f.x+f.width),Scale(f.y+52)}; s->frames[id-10]=frame;
            *f.edit=flat ? CreateWindowExW(0,L"EDIT",f.text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL|(f.edit==&s->start ? ES_NUMBER : 0),frame.left+Scale(9),frame.top+Scale(5),frame.right-frame.left-Scale(18),Scale(18),h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),app.instance,nullptr)
                : CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",f.text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL|(f.edit==&s->start ? ES_NUMBER : 0),Scale(f.x),Scale(f.y+24),Scale(f.width),Scale(28),h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),app.instance,nullptr);
            ++id; SetFont(*f.edit); SendMessageW(*f.edit,EM_SETLIMITTEXT,f.edit==&s->start ? 6 : 255,0);
        }
        s->note=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_ENDELLIPSIS,Scale(20),Scale(140),Scale(680),Scale(22),h,nullptr,app.instance,nullptr); SetFont(s->note,app.small);
        s->list=CreateWindowExW(flat ? 0 : WS_EX_CLIENTEDGE,WC_LISTVIEWW,L"Rename preview",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_NOSORTHEADER|LVS_SHOWSELALWAYS,Scale(20),Scale(166),Scale(680),Scale(292),h,nullptr,app.instance,nullptr); SetFont(s->list);
        if (flat) { Theme(s->list,L"Explorer",nullptr); QuietHeader(s->list,&app.bold); }
        ListView_SetExtendedListViewStyle(s->list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        const wchar_t* columns[]={L"Current name",L"New name",L"Check"}; const int widths[]={240,240,190};
        for (int i=0;i<3;++i) { LVCOLUMNW c={}; c.mask=LVCF_TEXT|LVCF_WIDTH; c.cx=Scale(widths[i]); c.pszText=const_cast<wchar_t*>(columns[i]); ListView_InsertColumn(s->list,i,&c); }
        const DWORD drawn=flat ? BS_OWNERDRAW : 0;
        s->ok=CreateWindowW(L"BUTTON",L"Rename",WS_CHILD|WS_VISIBLE|WS_TABSTOP|(flat ? drawn : BS_DEFPUSHBUTTON),Scale(510),Scale(482),Scale(90),Scale(32),h,reinterpret_cast<HMENU>(IDOK),app.instance,nullptr); SetFont(s->ok);
        HWND cancel=CreateWindowW(L"BUTTON",L"Cancel",WS_CHILD|WS_VISIBLE|WS_TABSTOP|drawn,Scale(610),Scale(482),Scale(90),Scale(32),h,reinterpret_cast<HMENU>(IDCANCEL),app.instance,nullptr); SetFont(cancel); s->cancel=cancel;
        if (flat) { TrackHover(s->ok); TrackHover(cancel); }
        RenameFonts(h,s); RECT proposed={}; GetWindowRect(h,&proposed); FitRename(h,s,proposed); LayoutRename(h,s);
        PreviewRename(s); SetFocus(s->pattern); SendMessageW(s->pattern,EM_SETSEL,0,-1); return 0;
    }
    if (message==WM_SIZE) { if (s->list) LayoutRename(h,s); return 0; }
    if (message==WM_DPICHANGED) { s->dpi=HIWORD(w); RenameFonts(h,s); FitRename(h,s,*reinterpret_cast<RECT*>(l)); LayoutRename(h,s); return 0; }
    if (message==WM_GETMINMAXINFO) { auto limits=reinterpret_cast<MINMAXINFO*>(l); limits->ptMinTrackSize={RenameScale(s,480),RenameScale(s,340)}; return 0; }
    if (message==WM_DESTROY) { DeleteObject(s->font); DeleteObject(s->bold); DeleteObject(s->smallFont); return 0; }
    if (message==WM_COMMAND) {
        if (HIWORD(w)==EN_CHANGE && LOWORD(w)>=10 && LOWORD(w)<=13) { PreviewRename(s); return 0; }
        if ((HIWORD(w)==EN_SETFOCUS || HIWORD(w)==EN_KILLFOCUS) && !app.highContrast) { InvalidateRect(h,nullptr,FALSE); return 0; } // the field frame follows the focus
        if (LOWORD(w)==IDOK && rename_pattern::ready(s->plan)) { s->accepted=true; s->done=true; DestroyWindow(h); return 0; }
        if (LOWORD(w)==IDCANCEL) { s->done=true; DestroyWindow(h); return 0; }
    }
    if (message==WM_CLOSE) { s->done=true; DestroyWindow(h); return 0; }
    if (message==WM_CTLCOLORSTATIC) { SetBkColor(reinterpret_cast<HDC>(w),app.highContrast ? GetSysColor(COLOR_WINDOW) : SURFACE); if (!app.highContrast) SetTextColor(reinterpret_cast<HDC>(w),MUTED);
        return reinterpret_cast<LRESULT>(app.highContrast ? GetSysColorBrush(COLOR_WINDOW) : app.white); } // labels on the white card
    if (!app.highContrast && message==WM_ERASEBKGND) return 1;
    if (!app.highContrast && message==WM_PAINT) { // canvas, one white card, field frames and the preview frame
        PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT c={}; GetClientRect(h,&c);
        HDC mem=CreateCompatibleDC(dc); HBITMAP bitmap=CreateCompatibleBitmap(dc,c.right>0 ? c.right : 1,c.bottom>0 ? c.bottom : 1); HGDIOBJ oldBitmap=SelectObject(mem,bitmap);
        HBRUSH ground=CreateSolidBrush(CANVAS); FillRect(mem,&c,ground); DeleteObject(ground);
        auto scale=[&](int n) { return RenameScale(s,n); };
        FillRound(mem,RECT{scale(10),scale(6),c.right-scale(10),c.bottom-scale(58)},scale(8),SURFACE,ColorRef(UiColors().hairline));
        HWND fields[4]={s->pattern,s->start,s->find,s->replace}; HWND focus=GetFocus();
        for (unsigned i=0;i<4;++i) PaintField(mem,s->frames[i],scale(5),focus==fields[i],true,scale(2));
        RECT box={}; GetWindowRect(s->list,&box); MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&box),2); InflateRect(&box,1,1); FillRound(mem,box,Scale(3),SURFACE,ColorRef(UiColors().hairline));
        BitBlt(dc,0,0,c.right,c.bottom,mem,0,0,SRCCOPY); SelectObject(mem,oldBitmap); DeleteObject(bitmap); DeleteDC(mem); EndPaint(h,&ps); return 0;
    }
    if (!app.highContrast && message==WM_DRAWITEM) { auto d=reinterpret_cast<DRAWITEMSTRUCT*>(l); PaintButton(d,s->font,s->bold,RenameScale(s,6),CANVAS,d->CtlID==IDOK,false,HotButton(d->hwndItem)); return TRUE; }
    return DefWindowProcW(h,message,w,l);
}
static bool ApplyRenames(const wchar_t* directory,const std::vector<std::wstring>& from,const std::vector<std::wstring>& to,const std::vector<ReviewedRename>& reviewed) {
    std::vector<ReviewedRename> expected;std::vector<const wchar_t*> a,b; for (size_t i=0;i<from.size();++i) if (from[i]!=to[i]) { a.push_back(from[i].c_str()); b.push_back(to[i].c_str());expected.push_back(reviewed[i]); }
    return a.empty() || RenameMany(directory,static_cast<unsigned>(a.size()),a.data(),b.data(),expected.data());
}
static void MultiRename() {
    Pane& p=app.panes[app.active]; RenameState state={};
    auto directory=CanonicalDirectory(p.path); if (!directory) { Alert(L"The folder is unavailable.",GetLastError()); return; }
    for (int i=ListView_GetNextItem(p.list,-1,LVNI_SELECTED);i>=0;i=ListView_GetNextItem(p.list,i,LVNI_SELECTED)) if (auto e=GetEntry(p,i)) state.names.push_back(e->name);
    std::vector<ReviewedRename> reviewed(state.names.size());
    bool prepared=true;for(size_t i=0;i<state.names.size();++i){auto path=Join(directory,state.names[i].c_str());prepared=path&&PrepareReviewedRename(path,reviewed[i]);Release(path);if(!prepared)break;}
    if(!prepared){ClearRenameReview(reviewed);Release(directory);Alert(L"An item could not be reviewed safely.",GetLastError());return;}
    // Every other name in the folder (not only the rows shown under a filter), so a clash is caught before renaming.
    auto pattern=Join(directory,L"*"); WIN32_FIND_DATAW data={}; HANDLE find=pattern ? FindFirstFileW(pattern,&data) : INVALID_HANDLE_VALUE; Release(pattern);
    if (find!=INVALID_HANDLE_VALUE) {
        do { if (Equal(data.cFileName,L".") || Equal(data.cFileName,L"..")) continue; bool selected=false; for (auto& n:state.names) selected|=rename_pattern::same(n,data.cFileName); if (!selected) state.others.push_back(data.cFileName); } while (FindNextFileW(find,&data));
        FindClose(find);
    }
    static bool registered=false;
    if (!registered) { WNDCLASSEXW wc={}; wc.cbSize=sizeof(wc); wc.hInstance=app.instance; wc.lpszClassName=L"WaymarkRenameDialog"; wc.lpfnWndProc=RenameProc; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1); registered=RegisterClassExW(&wc)!=0; }
    const DWORD style=WS_CAPTION|WS_SYSMENU|WS_POPUP|WS_THICKFRAME;
    RECT main; GetWindowRect(app.window,&main); RECT frame={0,0,Scale(720),Scale(528)}; AdjustWindowRectEx(&frame,style,FALSE,WS_EX_DLGMODALFRAME);
    const int width=frame.right-frame.left,height=frame.bottom-frame.top;
    EnableWindow(app.window,FALSE);
    HWND dialog=registered ? CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkRenameDialog",L"Waymark - Rename Several Items",style|WS_CLIPCHILDREN|WS_VISIBLE,
        main.left+(main.right-main.left-width)/2,main.top+(main.bottom-main.top-height)/2,width,height,app.window,nullptr,app.instance,&state) : nullptr;
    MSG msg={};
    while (dialog && !state.done && GetMessageW(&msg,nullptr,0,0)>0) if (!RouteSystemOverviewMessage(msg) && !IsDialogMessageW(dialog,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window);
    if (state.accepted) {
        std::vector<std::wstring> from,to; for (auto& planned:state.plan) { from.push_back(planned.from); to.push_back(planned.to); }
        if (ApplyRenames(directory,from,to,reviewed)) { ClearRenameReview(lastRename.reviewed);Release(lastRename.directory); lastRename.directory=directory;directory=nullptr; lastRename.shown=p.path; lastRename.from=from; lastRename.to=to;lastRename.reviewed=std::move(reviewed); }
        else if (GetLastError()==ERROR_PARTIAL_COPY) Alert(L"Renaming failed, and some items could not get their earlier names back. They are named .waymark-rename-<number>.tmp in this folder; rename them by hand.",ERROR_PARTIAL_COPY);
        else Alert(L"Nothing was renamed: an item changed, is in use, or a new name is already taken. Every item keeps its earlier name.",GetLastError());
    }
    ClearRenameReview(reviewed);Release(directory); RefreshAll();
}
static void UndoRename() {
    if (app.job) return;
    if (!lastRename.directory) { Status(L"There is no multi-rename to undo in this session."); return; }
    wchar_t text[1200]; swprintf_s(text,1200,L"Give the %u renamed items in %ls their earlier names?",static_cast<unsigned>(lastRename.from.size()),lastRename.shown.empty()?lastRename.directory:lastRename.shown.c_str());
    if (UiAsk(app.window,text,L"Undo rename",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return;
    if (ApplyRenames(lastRename.directory,lastRename.to,lastRename.from,lastRename.reviewed)) { Release(lastRename.directory); lastRename.directory=nullptr; lastRename.from.clear(); lastRename.to.clear();ClearRenameReview(lastRename.reviewed); }
    else Alert(L"The earlier names could not be given back: an item changed, is in use, or a name is taken. Nothing was changed.",GetLastError());
    RefreshAll();
}
static void Rename() {
    if (app.job) return;
    if (!RequireFolder(app.active)) return;
    Pane& p=app.panes[app.active];
    if (ListView_GetSelectedCount(p.list)>1) { MultiRename(); return; }
    if (ListView_GetSelectedCount(p.list)!=1) { UiAsk(app.window,L"Select one item to rename.",L"Rename",MB_OK|MB_ICONINFORMATION); return; }
    auto e=GetEntry(p,ListView_GetNextItem(p.list,-1,LVNI_SELECTED)); if (!e) return;
    wchar_t initial[260]={},name[260]={};CopyText(initial,260,e->name);
    auto path=Join(p.path,initial);ReviewedRename target={};
    bool prepared=path && PrepareReviewedRename(path,target);DWORD error=GetLastError();Release(path);
    if(!prepared){Alert(L"The selected item could not be prepared for rename.",error);FreeReviewedRename(target);return;}
    if(AskName(L"Waymark - Rename Item",initial,name) && !ApplyReviewedRename(target,name))
        Alert(L"The item changed, became unavailable, or could not be renamed. Existing names are never overwritten.",GetLastError());
    FreeReviewedRename(target);RefreshAll();
}
static void ShowHelp() {
    UiAsk(app.window,
        L"WayFile " WAYMARK_VERSION_TEXT L"\r\n\r\n"
        L"Portable file browsing and verified copying for Windows and compatible WinPE.\r\n\r\n"
        L"1. Open a source folder and a destination folder.\r\n"
        L"2. Select items with Ctrl or Shift.\r\n"
        L"3. Choose Copy A to B or Copy B to A, then review the job.\r\n\r\n"
        L"Ctrl+C copies; Ctrl+X cuts; Ctrl+V pastes; Delete uses the Recycle Bin where the drive has one; Shift+Delete deletes permanently.\r\n"
        L"Tools contains profile backups, history, recursive search, streams and existing shadow copies.\r\n"
        L"View toggles logarithmic size graphs. F5 copies; F6 switches workspaces; F2 renames; F7 creates a folder.\r\n"
        L"Split view toggles one/two panes (Ctrl+Shift+S), restoring the previous split layout. Drag dividers to resize.\r\n"
        L"Folder trees toggle navigation sidebars; Transfers opens job settings and progress.\r\n"
        L"Ctrl+T adds a tab; Ctrl+W closes it; Ctrl+Tab switches tabs.\r\n"
        L"Alt+Left/Right navigates history; Ctrl+L edits the path.\r\n"
        L"Ctrl+F filters names (press Enter); Ctrl+D adds a saved favorite.\r\n"
        L"Ctrl+R refreshes; click Name, Size, or Modified to sort.\r\n"
        L"Enter opens folders or associated files; Backspace goes up; Ctrl+A selects all.\r\n\r\n"
        L"Drag files from Explorer onto a pane or folder. Ctrl+C copies files to the clipboard; Ctrl+V reviews the copy or move. Shift+Delete deletes permanently.\r\n"
        L"File-list drops target the pane address; tree drops target that node. Dragging out hands copying to the receiving app. Alt+Enter opens Windows Properties.\r\n"
        L"Folder sizes scans logical data in the background; gray >= sizes are incomplete. Failures shows manual retry paths.\r\n\r\n"
        L"A read-only preflight reports file counts, estimated data size, and collisions before the transfer review. "
        L"Verification reads every byte again and checks named data streams when supported. "
        L"With Ask once selected, the first conflicting file prompts for Overwrite all, Skip all, or Keep both. The policy resets for the next job. "
        L"View log opens the last saved log after a job finishes. Tabs, filters, favorites and layout are saved beside the EXE. Navigation history and retry queues last for this session. "
        L"Cancel keeps completed files and removes the in-progress temporary file.\r\n\r\n"
        L"This preview does not implement full security ACL preservation, "
        L"locked-file backup, or work-order management. Links and encrypted files are skipped. Folder timestamps are preserved; folder permissions are not. Files copied from CD/DVD are made editable (read-only cleared). "
        L"Do not treat it as a complete system-backup tool.\r\n\r\n"
        L"No installer, account, network service, or expiration is required. Logs contain file paths and are saved in %LOCALAPPDATA%\\Waymark\\Logs when enabled.",
        L"About WayFile",MB_OK|MB_ICONINFORMATION);
}

struct DetailsState { HWND edit; bool done; };
static LRESULT CALLBACK DetailsProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto state=reinterpret_cast<DetailsState*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        state=static_cast<DetailsState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        state->edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_HSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|ES_AUTOHSCROLL,0,0,1,1,h,nullptr,app.instance,nullptr);
        SetFont(state->edit); SendMessageW(state->edit,EM_SETLIMITTEXT,2*1024*1024,0); return state->edit ? 0 : -1;
    }
    if (message==WM_CTLCOLOREDIT || message==WM_CTLCOLORSTATIC) {
        SetTextColor(reinterpret_cast<HDC>(w),INK); SetBkColor(reinterpret_cast<HDC>(w),SURFACE); return reinterpret_cast<LRESULT>(app.white);
    }
    if (message==WM_SIZE) { MoveWindow(state->edit,0,0,LOWORD(l),HIWORD(l),TRUE); return 0; }
    if (message==WM_CLOSE) { state->done=true; DestroyWindow(h); return 0; }
    return DefWindowProcW(h,message,w,l);
}
static void ShowDetails() {
    if (app.job) return;
    if (!app.lastLog[0]) { Status(L"No saved transfer log is available yet. Enable Save transfer log before starting a job."); return; }
    HANDLE file=CreateFileW(app.lastLog,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) { Alert(L"The transfer log could not be opened.",GetLastError()); return; }
    LARGE_INTEGER size={};
    if (!GetFileSizeEx(file,&size)) { DWORD error=GetLastError(); CloseHandle(file); Alert(L"The transfer log could not be read.",error); return; }
    DWORD length=size.QuadPart>1024*1024 ? 1024*1024 : static_cast<DWORD>(size.QuadPart),read=0;
    auto bytes=static_cast<char*>(Allocate(static_cast<SIZE_T>(length)+1));
    bool ok=bytes && ReadFile(file,bytes,length,&read,nullptr); CloseHandle(file);
    if (!ok) { Release(bytes); Alert(L"The transfer log could not be read.",ERROR_READ_FAULT); return; }
    int count=read ? MultiByteToWideChar(CP_UTF8,0,bytes,static_cast<int>(read),nullptr,0) : 0;
    auto text=static_cast<wchar_t*>(Allocate((static_cast<SIZE_T>(count)+1)*sizeof(wchar_t)));
    if (!text) { Release(bytes); return; }
    if (count) MultiByteToWideChar(CP_UTF8,0,bytes,static_cast<int>(read),text,count);
    Release(bytes); DetailsState state={}; RECT main; GetWindowRect(app.window,&main);
    EnableWindow(app.window,FALSE);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkTransferDetails",size.QuadPart>1024*1024 ? L"Waymark - Transfer Details (first 1 MB; full log is saved beside the app)" : L"Waymark - Transfer Details (saved log, read only)",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,main.left+Scale(30),main.top+Scale(40),Scale(820),Scale(490),app.window,nullptr,app.instance,&state);
    if (dialog) {
        SetWindowTextW(state.edit,text); SetFocus(state.edit); MSG message={};
        while (!state.done) {
            int result=GetMessageW(&message,nullptr,0,0);
            if (result<=0) { if (!result) PostQuitMessage(static_cast<int>(message.wParam)); break; }
            if(RouteSystemOverviewMessage(message))continue;
            if ((message.hwnd==dialog || IsChild(dialog,message.hwnd)) && message.message==WM_KEYDOWN && message.wParam==VK_ESCAPE) { SendMessageW(dialog,WM_CLOSE,0,0); continue; }
            if (!RouteSystemOverviewMessage(message) && !IsDialogMessageW(dialog,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
        }
    }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window); Release(text);
}

static void ResetTabFilters(Pane& p) {
    for(unsigned n=0;n<p.tabCount;++n){p.folders[n].filter[0]=0;p.folders[n].inspection=0;}
    p.sortColumn=0;p.descending=false;SetWindowTextW(p.filter,L"");ShowSortArrow(p);
}
static void RestoreWorkspace(SessionLoad (*load)(SavedSession&)) {
    static_assert(sizeof(wchar_t)==sizeof(char16_t),"UTF-16 session paths");
    SavedSession state; SessionLoad loaded=load(state);
    app.preserveSettings=loaded==SessionLoad::Invalid || loaded==SessionLoad::Unavailable;
    if (loaded!=SessionLoad::Loaded) {
        if (app.preserveSettings) Status(L"Saved workspace unavailable; existing settings file preserved");
        else { // first start: pane B opens a connected removable drive (a client's USB disk), so both panes do not show This PC
            const UINT previous=SetErrorMode(SEM_FAILCRITICALERRORS); const DWORD mask=GetLogicalDrives();
            for (unsigned d=2;d<26;++d) { if (!(mask&(1u<<d))) continue; const wchar_t root[]={static_cast<wchar_t>(L'A'+d),L':',L'\\',0};
                if (GetDriveTypeW(root)==DRIVE_REMOVABLE && GetVolumeInformationW(root,nullptr,0,nullptr,nullptr,nullptr,nullptr,0)) { Navigate(1,root,true); break; } }
            SetErrorMode(previous);
        }
        return;
    }
    app.views.current=static_cast<WorkspaceView>(state.view); app.views.split=static_cast<WorkspaceView>(state.splitView); app.active=state.active; app.split=static_cast<int>(state.split);
    app.logSizes=true; app.showTrees=(state.flags&1)!=0; app.showTransfers=(state.flags&2)!=0; app.autoSizes=app.sizeService && (state.flags&4)!=0;
    // Verification is opt-in on every launch, including with older settings.
    SendMessageW(app.verify,BM_SETCHECK,BST_UNCHECKED,0);
    SendMessageW(app.logging,BM_SETCHECK,(state.flags&16) ? BST_CHECKED : BST_UNCHECKED,0);
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i]; auto fallback=Duplicate(p.path); CancelPaneSizes(i);
        for (auto& tab:p.folders) tab.history.Clear();
        p.tabCount=state.tabCount[i]; p.selectedTab=state.selected[i]; app.treeWidths[i]=static_cast<int>(state.treeWidths[i]);
        for (unsigned n=0;n<p.tabCount;++n) {
            auto path=FromSessionText(state.tabs[i][n].path);
            p.folders[n].history.Push(path && *path ? path : fallback ? fallback : ComputerLocation);
            Release(path);
        }
        ResetTabFilters(p);
        const wchar_t* selected=p.folders[p.selectedTab].history.Current();
        if(!Navigate(i,selected,true,false))UnavailableTab(i,selected);
        Release(fallback);
    }
    for (unsigned i=0;i<state.favoriteCount;++i) {
        auto path=FromSessionText(state.favorites[i]); if (path) app.bookmarks[app.bookmarkCount++]=path;
    }
    FreeSession(state); SetActivePane(app.active);
}
static bool SaveCurrentWorkspace() {
    if (app.executableStorageLost) { SetLastError(ERROR_DEVICE_NOT_CONNECTED); return false; }
    if (app.preserveSettings) return false;
    // Own UTF-16 copies avoid aliasing wchar_t storage through char16_t pointers.
    bool complete=true;
    SavedSession state; state.view=static_cast<uint32_t>(app.views.current); state.splitView=static_cast<uint32_t>(app.views.split); state.active=app.active;
    state.split=static_cast<uint32_t>(app.split);
    state.flags=(app.logSizes ? 32u : 0u)|(app.showTrees ? 1u : 0u)|(app.showTransfers ? 2u : 0u)|(app.autoSizes ? 4u : 0u)|
        (SendMessageW(app.verify,BM_GETCHECK,0,0)==BST_CHECKED ? 8u : 0u)|
        (SendMessageW(app.logging,BM_GETCHECK,0,0)==BST_CHECKED ? 16u : 0u);
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i]; state.treeWidths[i]=static_cast<uint32_t>(app.treeWidths[i]);
        state.tabCount[i]=p.tabCount; state.selected[i]=p.selectedTab;
        for (unsigned n=0;n<p.tabCount;++n) {
            state.tabs[i][n].path=ToSessionText(p.folders[n].history.Current());
            state.tabs[i][n].filter=ToSessionText(p.folders[n].filter);
            if (!state.tabs[i][n].path || !state.tabs[i][n].filter) complete=false;
        }
    }
    state.favoriteCount=app.bookmarkCount;
    for (unsigned i=0;i<app.bookmarkCount;++i) { state.favorites[i]=ToSessionText(app.bookmarks[i]); if (!state.favorites[i]) complete=false; }
    bool ok=complete && SaveWorkspace(state); DWORD error=complete ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY;
    FreeSession(state); if (!ok) SetLastError(error); return ok;
}
static void ViewText(const wchar_t* title,const wchar_t* text) {
    DetailsState state={}; RECT main; GetWindowRect(app.window,&main); EnableWindow(app.window,FALSE);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkTransferDetails",title,WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        main.left+Scale(20),main.top+Scale(30),Scale(840),Scale(520),app.window,nullptr,app.instance,&state);
    if (dialog) {
        SetWindowTextW(state.edit,text); MSG message={};
        while (!state.done) {
            int result=GetMessageW(&message,nullptr,0,0); if (result<=0) { if (!result) PostQuitMessage(static_cast<int>(message.wParam)); break; }
            if(RouteSystemOverviewMessage(message))continue;
            if ((message.hwnd==dialog || IsChild(dialog,message.hwnd)) && message.message==WM_KEYDOWN && message.wParam==VK_ESCAPE) { SendMessageW(dialog,WM_CLOSE,0,0); continue; }
            if (!RouteSystemOverviewMessage(message) && !IsDialogMessageW(dialog,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
        }
    }
    EnableWindow(app.window,TRUE); SetActiveWindow(app.window);
}
static void ComputerOverview() {
#ifdef WAYMARK_SYSTEM_OVERVIEW
    ShowSystemOverview(app.instance,app.window);
#else
    MessageBoxW(app.window,L"Computer and storage overview is not included in this build.",L"WayFile",MB_OK|MB_ICONINFORMATION);
#endif
}
static bool AppendNote(wchar_t* text,unsigned capacity,unsigned& used,const wchar_t* value) {
    unsigned n=Length(value); if (n>=capacity-used) return false;
    CopyText(text+used,capacity-used,value); used+=n; return true;
}
static void ShowFailures() {
    constexpr unsigned capacity=524288;
    auto text=static_cast<wchar_t*>(Allocate(capacity*sizeof(wchar_t))); if (!text) return;
    unsigned used=0; AppendNote(text,capacity,used,L"Manual retry queue - original destinations are retained.\r\nThe queue lasts for this app session. File paths are also recorded in each job log.\r\n\r\n");
    for (auto item=app.failed;item;item=item->next) {
        wchar_t error[768]={}; ErrorText(item->error,error,768);
        unsigned required=Length(item->source)+Length(item->destination)+Length(error)+128;
        if (required>=capacity-used) { AppendNote(text,capacity,used,L"\r\nViewer limit reached; remaining items are still queued. See the full saved job logs.\r\n"); break; }
        AppendNote(text,capacity,used,L"From: "); AppendNote(text,capacity,used,item->source);
        if(item->fromMove)AppendNote(text,capacity,used,L"\r\nRetry policy: verified recovery copy; retain original source.");
        AppendNote(text,capacity,used,L"\r\nTo: "); AppendNote(text,capacity,used,item->destination);
        AppendNote(text,capacity,used,L"\r\nError: "); AppendNote(text,capacity,used,error); AppendNote(text,capacity,used,L"\r\n\r\n");
    }
    ViewText(L"Waymark - Failed Items (read only)",text); Release(text);
}
// The transfer on the shared progress card. Running: files done, current file and its own bar, then the figures
// that fit beside the text (the panel keeps one row). Afterwards: the result line from the status text.
static progress_card::Card TransferCard(int width) {
    progress_card::Card c; wchar_t status[1400]={}; GetWindowTextW(app.current,status,1400); const JobUpdate& u=app.stats;
    if (app.job && !app.haveStats) { wchar_t scan[256]={}; GetWindowTextW(app.summary,scan,256); c.title=L"Scanning selected items"; c.detail=scan; return c; }
    if (!app.job && !app.haveStats) { c.title=status; return c; }
    c.permille=u.plannedBytes ? static_cast<int>(RatioPixels(SaturatingSizeAdd(u.completedBytes,u.skippedBytes),u.plannedBytes,1000)) : app.job ? 0 : 1000;
    wchar_t a[32],b[32],text[160];
    if (app.job) {
        Number(a,32,u.copied+u.skipped+u.errors); Number(b,32,static_cast<unsigned>(u.plannedFiles));
        wsprintfW(text,L"%s %s of %s files",app.job->moving ? L"Moving" : L"Copying",a,b); c.title=text; c.detail=status; c.itemPermille=static_cast<int>(u.percent)*10;
        if (app.queuedCount) { wsprintfW(text,L" \u00b7 %u queued",app.queuedCount); c.title+=text; }
    } else { std::wstring line=app.result; const size_t bar=line.find(L" | "); c.title=line.substr(0,bar); if (bar!=std::wstring::npos) c.detail=line.substr(bar+3); c.tone=app.cardTone;
        if (status[0] && lstrcmpW(status,app.result)) c.detail=status; } // a newer message than the result
    const ULONGLONG rate=u.activeMilliseconds>=1000 ? u.completedBytes*1000/u.activeMilliseconds : 0; wchar_t speed[48]=L"-",left[48]=L"-",data[112];
    if (rate && !(app.job && app.paused)) { SizeText(speed,48,rate); lstrcatW(speed,L"/s"); } // a paused copy has no speed
    const ULONGLONG remaining=u.plannedBytes>u.completedBytes+u.skippedBytes ? u.plannedBytes-u.completedBytes-u.skippedBytes : 0;
    if (app.job && app.paused) CopyText(left,48,L"Paused");
    else if (app.job && rate && remaining) { const ULONGLONG s=remaining/rate; if (s>=3600) wsprintfW(left,L"%u h %u min",static_cast<unsigned>(s/3600),static_cast<unsigned>(s/60%60)); else if (s>=60) wsprintfW(left,L"about %u min",static_cast<unsigned>((s+30)/60)); else wsprintfW(left,L"%u s",static_cast<unsigned>(s)); }
    wchar_t done[48],planned[48]; SizeText(done,48,u.completedBytes); SizeText(planned,48,u.plannedBytes); wsprintfW(data,L"%s of %s",done,planned);
    Number(a,32,u.skipped); Number(b,32,u.errors); wsprintfW(text,L"%s \u00b7 %s",a,b);
    std::vector<progress_card::Figure> figures;
    if (u.skipped || u.errors) figures.push_back({L"Skipped \u00b7 errors",text,u.errors ? progress_card::Bad : progress_card::Warn});
    if (app.job) figures.push_back({L"Time left",left});
    figures.push_back({L"Data",data}); figures.push_back({app.job ? L"Speed" : L"Average speed",speed});
    figures.resize(std::min<size_t>(figures.size(),static_cast<size_t>(progress_card::figuresThatFit(width,true)))); c.figures=figures; return c;
}
static void RoundFill(HDC dc,RECT r,int radius,COLORREF fill,COLORREF edge) { FillRound(dc,r,radius,fill,edge==CLR_NONE ? fill : edge); }
static void PaintCard(DRAWITEMSTRUCT* d) {
    progress_card::Style style; style.dpi=app.dpi; style.title=app.bold; style.body=app.font; style.caption=app.small; style.strong=app.bold;
    style.back=SURFACE; style.ink=INK; style.muted=MUTED; style.track=ColorRef(UiColors().sizeTrack); style.highContrast=app.highContrast; style.round=RoundFill;
    const RECT r=d->rcItem; const int w=r.right-r.left,h=r.bottom-r.top; HDC mem=CreateCompatibleDC(d->hDC); HBITMAP bitmap=CreateCompatibleBitmap(d->hDC,w>0 ? w : 1,h>0 ? h : 1); HGDIOBJ old=SelectObject(mem,bitmap);
    const auto card=TransferCard(MulDiv(w,96,static_cast<int>(app.dpi))); progress_card::draw(mem,RECT{0,0,w,h},card,style); BitBlt(d->hDC,r.left,r.top,w,h,mem,0,0,SRCCOPY);
    SelectObject(mem,old); DeleteObject(bitmap); DeleteDC(mem);
}
// New figures: repaint, and give screen readers the same line (never from WM_DRAWITEM: setting the text repaints).
static void RefreshCard() { RECT r={}; GetClientRect(app.card,&r); SetWindowTextW(app.card,progress_card::summary(TransferCard(MulDiv(r.right,96,static_cast<int>(app.dpi)))).c_str()); InvalidateRect(app.card,nullptr,FALSE); }
static void ShowJobStats(const JobUpdate& u) {
    wchar_t copied[32],skipped[32],errors[32],committed[48],planned[48],speed[48],text[480];
    Number(copied,32,u.copied); Number(skipped,32,u.skipped); Number(errors,32,u.errors);
    SizeText(committed,48,u.completedBytes); SizeText(planned,48,u.plannedBytes);
    ULONGLONG seconds=u.activeMilliseconds/1000; SizeText(speed,48,seconds ? u.completedBytes/seconds : 0);
    wsprintfW(text,L"%s copied / %s skipped / %s errors | %s committed / %s planned | %s/s avg | file %u%%",
        copied,skipped,errors,committed,planned,speed,u.percent);
    if (app.queuedCount) { wchar_t queued[40]; wsprintfW(queued,L" | %u queued",app.queuedCount); lstrcatW(text,queued); }
    SetWindowTextW(app.summary,text);
    app.stats=u; app.haveStats=true; RefreshCard();
    if (app.job && u.plannedBytes) progress_card::taskbarProgress(app.window,RatioPixels(SaturatingSizeAdd(u.completedBytes,u.skippedBytes),u.plannedBytes,1000),1000,app.paused ? TBPF_PAUSED : TBPF_NORMAL);
}
static void (*completionWarningObserver)()=nullptr;
static void CompletionWarning(const wchar_t* text,const wchar_t* title){
    if(completionWarningObserver)completionWarningObserver();
    else UiAsk(app.window,text,title,MB_OK|MB_ICONWARNING);
}
static void (*launchQueued)(Job*)=LaunchJob; // the self-test records the start instead
static bool CompletedClipboardMove(const Job& job) {
    return job.moving && !job.canceled && !job.errors && !job.skipped && !job.filtered;
}
static void FinishTransfer(bool startNext=true) {
    auto done=app.job;
    if (!done || WaitForSingleObject(done->thread,0)!=WAIT_OBJECT_0) return;
    // Detach before any control notification or modal loop can re-enter cleanup.
    app.job=nullptr;
    for (auto task=done->first;task;task=task->next) if (task->retryItem && task->recovered) {
        FailedItem** at=&app.failed; while (*at && *at!=task->retryItem) at=&(*at)->next;
        if (*at) { auto remove=*at; *at=remove->next; remove->next=nullptr; FreeFailures(remove); }
    }
    bool denied=false;
    for (auto item=done->failures;item;item=item->next)
        denied=denied || item->error==ERROR_ACCESS_DENIED || item->error==ERROR_PRIVILEGE_NOT_HELD;
    bool full=MergeFailures(app.failed,done->failures);
    JobUpdate stats={}; stats.copied=done->copied; stats.skipped=done->skipped; stats.errors=done->errors;
    stats.completedBytes=done->completedBytes; stats.skippedBytes=done->skippedBytes; stats.plannedBytes=done->plannedBytes;
    stats.activeMilliseconds=done->copyStarted ? GetTickCount()-done->copyStarted-done->pausedMilliseconds : 0;
    ShowJobStats(stats);
    RememberCompletedJob(done);
    SetWindowTextW(app.current,done->storageDisconnected ? L"Transfer interrupted by disconnected storage - completed copies kept; review before retrying" : done->canceled ? L"Transfer canceled - completed copies were kept" : done->errors ?
        L"Finished with errors - inspect Failures and the job log" : done->skipped ? L"Finished - some items were skipped; originals retained" : done->moving ? L"Verified move finished" : done->copied ? L"Transfer complete - committed destination paths are in the job log/history" : L"No files copied - inspect the counts and job log");
    wchar_t result[1400]={};
    GetWindowTextW(app.current,result,400); lstrcatW(result,L" | To: "); lstrcpynW(result+Length(result),done->destinationLabel,900);
    if (done->filtered) { wchar_t count[32],note[96]; Number(count,32,done->filtered); wsprintfW(note,L" | %s file(s) did not match the filter and were left in place",count); if (Length(result)+Length(note)<1400) lstrcatW(result,note); }
    if (denied && Length(result)<1320)
        lstrcatW(result,L" | Access denied. More > Commands > Restart as administrator");
    CopyText(app.result,1400,result); SetWindowTextW(app.current,result);
    app.cardTone=done->errors || done->storageDisconnected ? progress_card::Bad : done->canceled || done->skipped ? progress_card::Warn : progress_card::Good; RefreshCard();
    SetThreadExecutionState(ES_CONTINUOUS); progress_card::taskbarProgress(app.window,0,0,done->errors ? TBPF_ERROR : TBPF_NOPROGRESS); progress_card::flashIfAway(app.window);
    bool warnLog=done->logFailed,warnQueue=done->queueIncomplete || !full;
    if (CompletedClipboardMove(*done)) ClearShellClipboard(app.window,done->clipboardSequence);
    FreeJob(done); app.paused=false; SetWindowTextW(app.pause,L"Pause"); JobControls(false); RefreshAll(false);
    if(warnLog)CompletionWarning(L"The transfer log could not be written completely.",L"Log incomplete");
    if(warnQueue)CompletionWarning(L"Some failed paths could not be retained in the retry queue. Inspect the full saved job log.",L"Retry queue incomplete");
    while (startNext && !app.closing && !app.job && app.queuedCount) { auto next=app.queued[0]; --app.queuedCount; memmove(app.queued,app.queued+1,app.queuedCount*sizeof(Job*)); launchQueued(next); }
}
static bool completionDetached=false;
static void ObserveCompletionOwnership(){completionDetached=app.job==nullptr;FinishTransfer();}
static DWORD WINAPI CompletedFixtureThread(void*){return 0;}
// A transfer added while one runs waits in the queue, then starts when that one finishes.
bool TestTransferQueue(){
    auto saved=static_cast<App*>(Allocate(sizeof(App)));if(!saved)return false;
    memcpy(saved,&app,sizeof(App));app={};
    wchar_t temp[MAX_PATH]={};GetTempPathW(MAX_PATH,temp);wchar_t name[64];wsprintfW(name,L"Waymark-queue-%lu",GetCurrentProcessId());
    auto root=Join(temp,name),source=root?Join(root,L"a.txt"):nullptr,target=root?Join(root,L"To"):nullptr;
    bool ok=source && target && CreateDirectoryW(root,nullptr) && CreateDirectoryW(target,nullptr);
    HANDLE f=ok?CreateFileW(source,GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr):INVALID_HANDLE_VALUE;ok=ok&&f!=INVALID_HANDLE_VALUE;if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
    Job running={};app.job=&running;
    wchar_t* paths[1]={source};ShellPaths files={1,paths};
    if(ok)ImportFiles(files,target);
    ok=ok && app.queuedCount==1 && app.job==&running && app.queued[0]->askOnConflict;
    static Job* started;started=nullptr;launchQueued=[](Job* j){started=j;};
    auto done=NewJob();ok=ok && done;
    if(done){done->thread=CreateThread(nullptr,0,CompletedFixtureThread,nullptr,0,nullptr);ok=ok && done->thread;
        if(done->thread){WaitForSingleObject(done->thread,INFINITE);app.job=done;FinishTransfer(false);ok=ok && app.queuedCount==1 && !started; // closing: nothing starts
            app.job=nullptr;FinishTransfer();ok=ok && !started; // no job finished: the queue waits
        } else FreeJob(done);}
    auto next=NewJob();ok=ok && next;
    if(next){next->thread=CreateThread(nullptr,0,CompletedFixtureThread,nullptr,0,nullptr);ok=ok && next->thread;
        if(next->thread){WaitForSingleObject(next->thread,INFINITE);app.job=next;FinishTransfer();ok=ok && app.queuedCount==0 && started && started!=next;} else FreeJob(next);}
    if(started)FreeJob(started);launchQueued=LaunchJob;
    ok=ok && !app.job;
    while(app.queuedCount)FreeJob(app.queued[--app.queuedCount]);
    if(source)DeleteFileW(source);if(target)RemoveDirectoryW(target);if(root)RemoveDirectoryW(root);Release(source);Release(target);Release(root);
    FreeCompletedJobs();memcpy(&app,saved,sizeof(App));Release(saved);return ok;
}
bool TestTransferCompletionPolicies(const wchar_t* fixtureRoot) {
    auto saved=static_cast<App*>(Allocate(sizeof(App))); if (!saved) return false;
    memcpy(saved,&app,sizeof(App)); app={};
    auto path=Join(fixtureRoot,L"saved-log.tsv");
    Job job={}; job.log=INVALID_HANDLE_VALUE;
    CopyText(app.lastLog,PATH_LIMIT,L"earlier log");
    RememberJobLog(job);
    bool ok=Equal(app.lastLog,L"earlier log");
    CopyText(job.logPath,PATH_LIMIT,L"failed log path");
    RememberJobLog(job);
    ok=ok && Equal(app.lastLog,L"earlier log");
    if (path) job.log=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    CopyText(job.logPath,PATH_LIMIT,path);
    RememberJobLog(job);
    ok=ok && path && job.log!=INVALID_HANDLE_VALUE && Equal(app.lastLog,path);
    if (job.log!=INVALID_HANDLE_VALUE) CloseHandle(job.log);
    Release(path);
    job.moving=true; job.filtered=1;
    ok=ok && !CompletedClipboardMove(job);
    job.filtered=0;
    ok=ok && CompletedClipboardMove(job);
    memcpy(&app,saved,sizeof(App)); Release(saved); return ok;
}
bool TestCompletionOwnership(){
    auto saved=static_cast<App*>(Allocate(sizeof(App)));if(!saved)return false;
    memcpy(saved,&app,sizeof(App));app={};
    auto job=NewJob();bool ok=job!=nullptr;
    if(job){job->sourceLabel=Duplicate(L"fixture source");job->destinationLabel=Duplicate(L"fixture destination");job->logFailed=true;
        job->thread=CreateThread(nullptr,0,CompletedFixtureThread,nullptr,0,nullptr);
        ok=job->sourceLabel && job->destinationLabel && job->thread;
        if(ok){WaitForSingleObject(job->thread,INFINITE);app.job=job;completionWarningObserver=ObserveCompletionOwnership;completionDetached=false;
            FinishTransfer();ok=completionDetached && !app.job;completionWarningObserver=nullptr;}
        else FreeJob(job);
    }
    FreeCompletedJobs();memcpy(&app,saved,sizeof(App));Release(saved);return ok;
}
static void ShowPane(Pane& p,bool visible) {
    HWND controls[]={p.pathEdit,p.drive,p.list,p.go,p.up,p.label,p.summary,p.back,p.forward,p.tabs,p.filter,p.plus,p.close,p.space,p.spaceBar};
    for (HWND control:controls) ShowWindow(control,visible ? SW_SHOWNA : SW_HIDE);
    ShowWindow(p.tree,visible && app.showTrees ? SW_SHOWNA : SW_HIDE);
    ShowWindow(p.treeLabel,visible && app.showTrees ? SW_SHOWNA : SW_HIDE);
}
static void OpenWindowsUtility(UINT id) {
    wchar_t directory[MAX_PATH+1]={};
    if(id==ID_EXPLORER) { if(!RequireFolder(app.active))return; if(!OpenShellFile(app.window,app.panes[app.active].path))Alert(L"Windows Explorer could not open this folder.",GetLastError());return; }
    if(!GetSystemDirectoryW(directory,MAX_PATH))return;
    const wchar_t* name=id==ID_DISKMGMT?L"diskmgmt.msc":id==ID_DEVICE_MANAGER?L"devmgmt.msc":L"cmd.exe";
    auto path=Join(directory,name);
    if(path && !OpenShellFile(app.window,path))Alert(L"This Windows utility is unavailable in the running environment.",GetLastError());
    Release(path);
}
// The path and filter edits have no border of their own; the house rounded field frame is painted behind them (PaintBackground).
static ViewRect PaneFieldText(ViewRect frame,int vertical) { return {frame.x+8,frame.y+vertical,frame.w-16,frame.h-2*vertical}; }
// With no transfer panel the status bar carries the active pane's summary and capacity (the panes have no footer line of their own).
static void PlaceStatusRow() {
    if(!app.window || app.showTransfers) return;
    RECT r; GetClientRect(app.window,&r);
    const int width=MulDiv(r.right,96,static_cast<int>(app.dpi)),y=MulDiv(r.bottom,96,static_cast<int>(app.dpi))-29;
    const int total=width-26,textWidth=width>=1000 ? 260 : 200,meter=width>=1000 ? 120 : 56,summaryWidth=ViewClamp((total-meter-8-textWidth)*55/100,180,380);
    const int statusWidth=total-meter-8-textWidth-summaryWidth-16,x=13;
    Place(app.current,13+summaryWidth+meter+textWidth+32,y,statusWidth>0 ? statusWidth : 0,21);
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i]; const bool mine=app.layout.visible[i] && i==app.active;
        ShowWindow(p.summary,mine ? SW_SHOWNA : SW_HIDE); ShowWindow(p.space,mine ? SW_SHOWNA : SW_HIDE);
        ShowWindow(p.spaceBar,mine && !p.computer && !p.unavailable && p.capacityKnown ? SW_SHOWNA : SW_HIDE);
        if (mine) { Place(p.summary,x,y,summaryWidth,21); Place(p.spaceBar,x+summaryWidth+8,y+7,meter,7); Place(p.space,x+summaryWidth+16+meter,y+1,textWidth,19); }
    }
}
static void Layout() {
    RECT r; GetClientRect(app.window,&r);
    int width=MulDiv(r.right,96,static_cast<int>(app.dpi)),height=MulDiv(r.bottom,96,static_cast<int>(app.dpi));
    app.layout=CalculateWorkspaceLayout(width,height,app.views.current,app.active,app.split,app.showTransfers,app.showTrees,app.treeWidths);
    // Explorer command band; advanced transfer directions remain in Commands.
    HWND hidden[]={app.title,app.subtitle,app.badge,app.help,app.sizes,app.failures};
    for(HWND h:hidden) ShowWindow(h,SW_HIDE);
    // Ribbon buttons are sized from their measured labels (body and semibold faces, DIP) so nothing clips at any DPI or window width.
    int labelWidth[BandCount]={}; HDC measure=GetDC(app.window);
    for(int b=0;b<BandCount;++b) if(BandLabels[b]) {
        int most=0; for(HFONT f:{app.font,app.bold}) { HGDIOBJ old=SelectObject(measure,f); SIZE size={}; GetTextExtentPoint32W(measure,BandLabels[b],lstrlenW(BandLabels[b]),&size); SelectObject(measure,old); if(size.cx>most) most=size.cx; }
        labelWidth[b]=(most*96+static_cast<int>(app.dpi)-1)/static_cast<int>(app.dpi);
    }
    ReleaseDC(app.window,measure);
    app.commandBand=CalculateCommandBand(width,labelWidth,app.hasWaymarkHome);
    HWND bandControls[]={app.folder,app.copyFiles,app.cutFiles,app.pasteFiles,app.rename,app.deleteFiles,app.refresh,
        nullptr,app.computer,app.layoutViews[0],app.trees,app.transfers,nullptr,app.copyRight,app.copyLeft,app.layoutViews[1],app.layoutViews[2],app.toolsButton,app.favorites,app.supportMenu};
    for(unsigned i=0;i<BandCount;++i) {
        const auto& box=app.commandBand.buttons[i];Place(bandControls[i],box.x,box.y+28,box.w,box.h); ShowWindow(bandControls[i],app.ribbonPage==0 && box.w>0?SW_SHOWNA:SW_HIDE);
    }
    ShowWindow(app.view,SW_HIDE); ShowWindow(app.splitView,SW_HIDE);
    bool split=app.views.current!=WorkspaceView::Single;
    ShowWindow(app.copyRight,split && app.ribbonPage==0 ? SW_SHOWNA : SW_HIDE); ShowWindow(app.copyLeft,split && app.ribbonPage==0 ? SW_SHOWNA : SW_HIDE);
    Place(app.ribbon,8,0,width-92,28); Place(moreButton,width-82,0,74,28);
    for(unsigned i=0;i<sizeof(ribbonActions)/sizeof(ribbonActions[0]);++i) {
        const auto& action=ribbonActions[i];ViewRect box=action.box;
        if(action.page==0){box=app.commandBand.buttons[action.id==ID_NEW_TAB?BandFavorites:BandToolkit];box.y+=28;}
        Place(app.ribbonButtons[i],box.x,box.y,box.w,box.h);
        ShowWindow(app.ribbonButtons[i],app.ribbonPage==action.page?SW_SHOWNA:SW_HIDE);
        EnableWindow(app.ribbonButtons[i],!(app.job && (action.id==ID_SIZES || action.id==ID_STREAMS || action.id==ID_SEARCH || action.id==ID_PROFILES || action.id==ID_SHADOWS || action.id==ID_HISTORY || action.id==ID_COMPARE || action.id==ID_CHECKSUMS)));
    }
    SendMessageW(app.preset,CB_SETITEMHEIGHT,(WPARAM)-1,Scale(24));
    Place(app.preset,152,61,206,180); ShowWindow(app.preset,app.ribbonPage==1?SW_SHOWNA:SW_HIDE);
    SendMessageW(app.preset,CB_SETCURSEL,Inspection(),0);
    SendMessageW(app.view,CB_SETCURSEL,static_cast<WPARAM>(app.views.current),0);
    HMENU menu=commandMenu;
    if (menu) {
        CheckMenuRadioItem(menu,ID_VIEW_STACKED,ID_VIEW_SINGLE,ID_VIEW_STACKED+static_cast<UINT>(app.views.current),MF_BYCOMMAND);
        CheckMenuItem(menu,ID_SPLIT_VIEW,MF_BYCOMMAND|(app.views.current!=WorkspaceView::Single ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu,ID_TREES,MF_BYCOMMAND|(app.showTrees ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu,ID_TRANSFERS,MF_BYCOMMAND|(app.showTransfers ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu,ID_LOG_SCALE,MF_BYCOMMAND|(app.logSizes ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu,ID_SIZES,MF_BYCOMMAND|(app.autoSizes ? MF_CHECKED : MF_UNCHECKED));
        EnableMenuItem(menu,ID_SIZES,MF_BYCOMMAND|(!app.job && app.sizeService ? MF_ENABLED : MF_GRAYED));
    }
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i]; const auto& box=app.layout.panes[i];
        const wchar_t* names[]={L"Name",p.computer?L"Capacity":L"Size",p.computer?L"Usage":L"Visualization",p.computer?L"Available":L"Modified",L"Type",L"H",L"R",L"S",L"Access"};
        for(int col=0;col<9;++col){LVCOLUMNW header={};header.mask=LVCF_TEXT;header.pszText=const_cast<wchar_t*>(names[col]);ListView_SetColumn(p.list,col,&header);}
        ShowPane(p,app.layout.visible[i]); if (!app.layout.visible[i]) continue;
        auto g=CalculatePaneGeometry(box,app.layout.treeWidths[i],app.showTrees,p.tabCount>1,app.showTransfers);
        app.layout.treeDividers[i]={g.tree.x+g.tree.w,g.tree.y,6,app.showTrees ? g.tree.h-12 : 0}; // the tree starts higher in a pane without a tab strip

        auto place=[](HWND control,ViewRect r) { Place(control,r.x,r.y,r.w,r.h); };
        ShowWindow(p.tabs,p.tabCount>1?SW_SHOWNA:SW_HIDE);ShowWindow(p.plus,SW_SHOWNA);ShowWindow(p.close,SW_HIDE);
        place(p.label,g.label); place(p.tabs,g.tabs);
        SendMessageW(p.tabs,TCM_SETITEMSIZE,0,MAKELPARAM(Scale(ViewClamp(g.tabs.w/static_cast<int>(p.tabCount),112,196)),Scale(26)));
        InvalidateRect(p.tabs,nullptr,FALSE); place(p.plus,g.plus); place(p.close,g.close); place(p.back,g.back); place(p.forward,g.forward); place(p.up,g.up);
        place(p.drive,g.drive); ShowWindow(p.drive,g.driveVisible ? SW_SHOWNA : SW_HIDE); place(p.pathEdit,PaneFieldText(g.path,3)); ShowWindow(p.go,SW_HIDE);
        place(p.treeLabel,g.treeLabel); place(p.tree,g.tree); place(p.filter,PaneFieldText(g.filter,2)); place(p.list,g.list);
        place(p.summary,g.summary); place(p.space,g.space); place(p.spaceBar,g.spaceBar); ShowWindow(p.spaceBar,!p.computer && !p.unavailable && p.capacityKnown ? SW_SHOWNA : SW_HIDE);
        const int* columns=g.columns;
        int driveColumns[9]={};
        if (p.computer) {
            const int minimumName=116;
            const int available=g.list.w>18 ? g.list.w-18 : 0;
            int capacity=g.list.w>=420 ? 90 : 72;
            if (available<minimumName+capacity) capacity=0;
            const int free=g.list.w>=620 ? 110 : 0;
            const int kind=g.list.w>=800 ? 110 : 0;
            int usage=ViewClamp(available-minimumName-capacity-free-kind,0,g.list.w>=420 ? 160 : 110);
            if (usage<90) usage=0; // Allow room for the percentage and meter together.
            driveColumns[0]=available-capacity-usage-free-kind;
            driveColumns[1]=capacity;
            driveColumns[2]=usage;
            driveColumns[3]=free;
            driveColumns[4]=kind;
            columns=driveColumns;
        }
        for (unsigned c=0;c<9;++c) ListView_SetColumnWidth(p.list,c,Scale(columns[c]));
    }
    HWND panel[]={app.verify,app.logging,app.card,app.pause,app.cancel,app.retry};
    ShowWindow(app.summary,SW_HIDE); ShowWindow(app.current,app.showTransfers ? SW_HIDE : SW_SHOWNA); // the card shows both while the panel is open
    for (HWND control:panel) ShowWindow(control,app.showTransfers ? SW_SHOWNA : SW_HIDE);
    if (app.showTransfers) {
        const bool compact=TransfersCompact(width,height);
        if (compact) { Place(app.verify,13,height-98,183,25); Place(app.logging,13,height-70,183,25); Place(app.retry,13,height-42,183,25); }
        else { Place(app.verify,13,height-128,165,25); Place(app.logging,188,height-128,176,25); Place(app.retry,width-204,height-128,183,25); }
        const int cardX=compact ? 206 : 13,cardWidth=width-212-cardX; progress_card::Card running; running.permille=0; running.itemPermille=0; Place(app.card,cardX,compact ? height-96 : height-98,cardWidth,progress_card::height(running,cardWidth)); // sized for a running copy, the tallest state
        Place(app.pause,width-205,height-70,92,29); Place(app.cancel,width-109,height-70,92,29); // 92 DIP: icon plus "Cancel" without an ellipsis at 150 %
    } else PlaceStatusRow();
    InvalidateRect(app.window,nullptr,FALSE); RedrawWindow(app.window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN); // paint before WM_SIZE returns, no erase
}
static void SetView(WorkspaceView view) {
    app.views.Select(view); Layout(); SetFocus(app.panes[app.active].list);
}
static void PaintBackground(HDC dc) {
    RECT r; GetClientRect(app.window,&r); RECT rest=r; rest.top=Scale(132); FillRect(dc,&rest,app.background);
    RECT top={0,0,r.right,Scale(132)}; FillRect(dc,&top,app.white); // each pixel painted once
    int height=MulDiv(r.bottom,96,static_cast<int>(app.dpi));
    HGDIOBJ oldPen=SelectObject(dc,GetStockObject(DC_PEN)),oldBrush=SelectObject(dc,app.white);
    SetDCPenColor(dc,BORDER);
    for(unsigned i=0;app.ribbonPage==0 && i<6;++i) {
        const auto& line=app.commandBand.separators[i];
        MoveToEx(dc,Scale(line.x),Scale(line.y+28),nullptr);LineTo(dc,Scale(line.x),Scale(line.y+28+line.h));
    }
    auto previousFont=SelectObject(dc,app.small);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,MUTED);
    const wchar_t* groupNames[]={L"Create",L"Clipboard",L"Organize",L"System",L"Workspace",L"Location",L"Transfers",L"Waymark"};
    for(unsigned i=0;app.ribbonPage==0 && i<8;++i){const auto& b=app.commandBand.labels[i];RECT caption={Scale(b.x),Scale(b.y+28),Scale(b.x+b.w),Scale(b.y+28+b.h)};DrawTextW(dc,groupNames[i],-1,&caption,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);}
    if(app.ribbonPage) {
        const wchar_t* names[4]={};int xs[4]={},ws[4]={};unsigned count=0;
        if(app.ribbonPage==1){names[0]=L"Find";names[1]=L"Show in this tab";names[2]=L"Selection";names[3]=L"Inspect";int a[]={8,152,382,526},b[]={120,206,120,154};for(unsigned i=0;i<4;++i){xs[i]=a[i];ws[i]=b[i];}count=4;}
        if(app.ribbonPage==2){names[0]=L"Waymark tools";names[1]=L"Windows";names[2]=L"Management";names[3]=L"Files";int a[]={8,186,388,576},b[]={154,178,164,172};for(unsigned i=0;i<4;++i){xs[i]=a[i];ws[i]=b[i];}count=4;}
        if(app.ribbonPage==3){names[0]=L"Size display";names[1]=L"Window";names[2]=L"Workspace";int a[]={8,240,468},b[]={208,204,180};for(unsigned i=0;i<3;++i){xs[i]=a[i];ws[i]=b[i];}count=3;}
        for(unsigned i=0;i<count;++i){RECT label={Scale(xs[i]),Scale(30),Scale(xs[i]+ws[i]),Scale(46)};DrawTextW(dc,names[i],-1,&label,DT_CENTER|DT_VCENTER|DT_SINGLELINE);if(i){MoveToEx(dc,Scale(xs[i]-12),Scale(38),nullptr);LineTo(dc,Scale(xs[i]-12),Scale(116));}}
    }
    SelectObject(dc,previousFont);
    MoveToEx(dc,0,Scale(129),nullptr);LineTo(dc,r.right,Scale(129));
    for (unsigned i=0;i<2;++i) if (app.layout.visible[i]) {
        const auto& b=app.layout.panes[i]; Rectangle(dc,Scale(b.x),Scale(b.y),Scale(b.x+b.w),Scale(b.y+b.h));
        RECT band={Scale(b.x+1),Scale(b.y+2),Scale(b.x+b.w-1),Scale(b.y+(app.panes[i].tabCount>1 ? 30 : 34))}; FillRect(dc,&band,i==app.active ? app.tint : app.stripe);
    }
    Rectangle(dc,Scale(8),Scale(height-TransfersPanelHeight(MulDiv(r.right,96,static_cast<int>(app.dpi)),height,app.showTransfers)+6),r.right-Scale(8),Scale(height-6));
    HBRUSH accent=CreateSolidBrush(ACCENT); SelectObject(dc,accent); SelectObject(dc,GetStockObject(NULL_PEN));
    if (app.layout.visible[app.active]) {
        const auto& b=app.layout.panes[app.active]; Rectangle(dc,Scale(b.x),Scale(b.y),Scale(b.x+b.w),Scale(b.y+2));
    }
    SelectObject(dc,GetStockObject(DC_PEN)); SetDCPenColor(dc,BORDER);
    for (const auto& b:app.layout.treeDividers) if (b.w>0 && b.h>0) {
        MoveToEx(dc,Scale(b.x+3),Scale(b.y),nullptr); LineTo(dc,Scale(b.x+3),Scale(b.y+b.h));
    }
    const auto& d=app.layout.divider;
    if (d.w>0 && d.h>0) {
        if (app.views.current==WorkspaceView::Stacked) { MoveToEx(dc,Scale(d.x+8),Scale(d.y+4),nullptr); LineTo(dc,Scale(d.x+d.w-8),Scale(d.y+4)); }
        else { MoveToEx(dc,Scale(d.x+4),Scale(d.y+8),nullptr); LineTo(dc,Scale(d.x+4),Scale(d.y+d.h-8)); }
    }
    SelectObject(dc,oldPen); SelectObject(dc,oldBrush); DeleteObject(accent);
    for (unsigned i=0;i<2;++i) if (app.layout.visible[i]) {
        Pane& p=app.panes[i]; auto g=CalculatePaneGeometry(app.layout.panes[i],app.layout.treeWidths[i],app.showTrees,p.tabCount>1,app.showTransfers);
        const std::pair<ViewRect,HWND> fields[]={{g.path,p.pathEdit},{g.filter,p.filter}};
        for (const auto& f:fields) { RECT frame={Scale(f.first.x),Scale(f.first.y),Scale(f.first.x+f.first.w)-1,Scale(f.first.y+f.first.h)-1}; if (app.highContrast) FrameRect(dc,&frame,GetSysColorBrush(COLOR_WINDOWTEXT)); else PaintField(dc,frame,Scale(5),GetFocus()==f.second,IsWindowEnabled(f.second)!=FALSE,Scale(2)); }
    }
}
static ToolbarIcon ButtonIcon(UINT id) {
    switch (id) {
    case ID_COPY_RIGHT:return ToolbarIcon::CopyRight;
    case ID_COPY_LEFT:return ToolbarIcon::CopyLeft;
    case ID_SPLIT_VIEW:case ID_VIEW_COLUMNS:return ToolbarIcon::Split;
    case ID_VIEW_STACKED:return ToolbarIcon::Stacked;
    case ID_VIEW_SINGLE:return ToolbarIcon::Single;
    case ID_BACK0:case ID_BACK1:return ToolbarIcon::Back;
    case ID_FORWARD0:case ID_FORWARD1:return ToolbarIcon::Forward;
    case ID_UP0:case ID_UP1:return ToolbarIcon::Up;
    case ID_CLOSE_PANE0:case ID_CLOSE_PANE1:return ToolbarIcon::Close;
    case ID_NEW_FOLDER:return ToolbarIcon::NewFolder;
    case ID_RENAME:return ToolbarIcon::Rename;
    case ID_REFRESH: case ID_RETRY:return ToolbarIcon::Refresh;
    case ID_FAVORITES:return ToolbarIcon::Favorites;
    case ID_DETAILS:return ToolbarIcon::Log;
    case ID_TREES:return ToolbarIcon::Trees;
    case ID_TRANSFERS:case ID_TRANSFER_VIEW:return ToolbarIcon::Transfers;
    case ID_SIZES:return ToolbarIcon::Sizes;
    case ID_FAILURES:return ToolbarIcon::Warning;
    case ID_HOME: case ID_COMPUTER:return ToolbarIcon::Computer;
    case ID_SHELL_COPY:return ToolbarIcon::Copy;
    case ID_CUT:return ToolbarIcon::Cut;
    case ID_SHELL_PASTE:return ToolbarIcon::Paste;
    case ID_DELETE:return ToolbarIcon::Delete;
    case ID_SUPPORT_MENU:case ID_OPEN_TOOLKIT:return ToolbarIcon::Toolkit;
    case ID_SHELL_OPEN:return ToolbarIcon::Open; // menu-only commands
    case ID_OPEN_TAB:return ToolbarIcon::NewTab;
    case ID_DUP_TAB:return ToolbarIcon::Copy;
    case ID_CLOSE_TAB:return ToolbarIcon::Close;
    case ID_ADD_FAVORITE:return ToolbarIcon::Favorites;
    case ID_ACCESS:return ToolbarIcon::Checksum;
    case ID_SAFE_REMOVE:return ToolbarIcon::Eject;
    case ID_RESTART_ADMIN:return ToolbarIcon::Warning;
    case ID_OPEN_WITH:return ToolbarIcon::OpenWith;
    case ID_COMPRESS:return ToolbarIcon::Compress;
    case ID_DECOMPRESS:return ToolbarIcon::Extract;
    case ID_EXPLORER:return ToolbarIcon::Folder;
    case ID_BACK:return ToolbarIcon::Back;
    case ID_FORWARD:return ToolbarIcon::Forward;
    case ID_COPY_ACTIVE:return ToolbarIcon::CopyRight;
    case ID_PAUSE:return ToolbarIcon::Transfers;
    case ID_CANCEL:case ID_EXIT:return ToolbarIcon::Close;
    case ID_UNDO_RENAME:return ToolbarIcon::Rename;
    case ID_FILE_UPDATE:case ID_HELP:return ToolbarIcon::Properties;
    default:break;
    }
    for(const auto& action:ribbonActions) if(action.id==id)return action.icon;
    return ToolbarIcon::Count;
}
static const wchar_t FluentCodes[]={0xE8DE,0xE8F5,0xE8A0,0xE8F4,0xE8AC,0xE72C,0xE734,0xE8A5,0xE8FD,0xE8AB,0xE9D2,0xE7BA,0xE7F4,0xE8C8,0xE8C6,0xE77F,0xE74D,0xE90F,0xE721,0xE946,0xE81C,0xE713,0xE8A7,0xE72B,0xE72A,0xE74A,0xE8A1,0xF16B,0xE711,0xE7C4,0xEA18,0xE8E5,0xE8AD,0xE838,0xF847,0xE7B8,0xE8DA}; // indexed by ToolbarIcon
static_assert(sizeof(FluentCodes)/sizeof(FluentCodes[0])==static_cast<size_t>(ToolbarIcon::Count),"one Fluent codepoint per ToolbarIcon");
static struct GlyphSlot { int px; HFONT font; } glyphSlots[4]; // icon font per pixel size at the current DPI; font stays null when no icon font is installed
static void FreeGlyphFonts() { for(auto& s:glyphSlots){ if(s.font)DeleteObject(s.font); s={}; } }
static HFONT GlyphFont(HDC dc,int px) {
    for(auto& s:glyphSlots) if(s.px==px) return s.font;
    for(auto& s:glyphSlots) if(!s.px) {
        s.px=px;
        for(const wchar_t* face:{L"Segoe Fluent Icons",L"Segoe MDL2 Assets"}) {
            HFONT f=CreateFontW(-px,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_TT_ONLY_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face); if(!f) continue;
            HGDIOBJ old=SelectObject(dc,f); wchar_t got[LF_FACESIZE]={}; GetTextFaceW(dc,LF_FACESIZE,got); SelectObject(dc,old);
            if(!lstrcmpiW(got,face)) { s.font=f; break; } // CreateFont silently substitutes, so confirm the face
            DeleteObject(f);
        }
        return s.font;
    }
    return nullptr;
}
static bool FontGlyph(HDC dc,UINT id,int x,int y,COLORREF color,int px) {
    wchar_t code=0; auto glyph=ButtonIcon(id);
    if(id==ID_CLEAR_FILTER) code=0xE894; else if(id==ID_COPY_PATH) code=0xE71B; else if(glyph!=ToolbarIcon::Count) code=FluentCodes[static_cast<int>(glyph)];
    HFONT font=code ? GlyphFont(dc,px) : nullptr; if(!font) return false;
    HGDIOBJ old=SelectObject(dc,font); WORD index=0;
    bool drawn=GetGlyphIndicesW(dc,&code,1,&index,GGI_MARK_NONEXISTING_GLYPHS)!=GDI_ERROR && index!=0xFFFF; // MDL2 lacks a few newer codepoints
    if(drawn) {
        COLORREF oldColor=SetTextColor(dc,color); int oldMode=SetBkMode(dc,TRANSPARENT); RECT box={x,y,x+px,y+px};
        DrawTextW(dc,&code,1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_NOCLIP);
        SetBkMode(dc,oldMode); SetTextColor(dc,oldColor);
    }
    SelectObject(dc,old); return drawn;
}
static void CommandGlyph(HDC dc,UINT id,int x,int y,COLORREF color,bool fullColor,int size=20) {
    if(FontGlyph(dc,id,x,y,color,Scale(size))) return;
    if(fullColor && !app.highContrast) {
        auto glyph=ButtonIcon(id);
        if(glyph!=ToolbarIcon::Count) {
            HICON icon=(HICON)LoadImageW(app.instance,MAKEINTRESOURCEW(300+static_cast<int>(glyph)),IMAGE_ICON,Scale(size),Scale(size),LR_SHARED);
            if(icon){DrawIconEx(dc,x,y,icon,Scale(size),Scale(size),0,nullptr,DI_NORMAL);return;}
        }
    }
    DrawLineIcon(dc,ButtonIcon(id),x,y,Scale(size),color,Scale(2));
}
static void DrawButton(DRAWITEMSTRUCT* draw) {
    UINT id=draw->CtlID;
    bool primary=(id==ID_COPY_RIGHT && app.active==0) || (id==ID_COPY_LEFT && app.active==1);
    bool toggled=(id==ID_TRANSFER_VIEW && app.job && app.showTransfers) || (id>=ID_VIEW_STACKED && id<=ID_VIEW_SINGLE && static_cast<UINT>(app.views.current)==id-ID_VIEW_STACKED) || (id==ID_SPLIT_VIEW && app.views.current!=WorkspaceView::Single) || (id==ID_TREES && app.showTrees) || (id==ID_TRANSFERS && app.showTransfers) || (id==ID_SIZES && app.autoSizes) || (id==ID_LOG_SCALE && app.logSizes) || (id==ID_TOPMOST && app.topmost);
    bool disabled=(draw->itemState&ODS_DISABLED)!=0,pressed=(draw->itemState&ODS_SELECTED)!=0,hover=app.hoverButton==draw->hwndItem;
    bool setting=false; // the Options page's on/off settings show a switch, not a pressed button
    if(id==ID_SIZES||id==ID_LOG_SCALE||id==ID_TOPMOST)for(unsigned i=0;i<sizeof(ribbonActions)/sizeof(ribbonActions[0]);++i)if(app.ribbonButtons[i]==draw->hwndItem&&ribbonActions[i].page==3)setting=true;
    const bool on=toggled; if(setting) toggled=false;
    if ((id==ID_GO0 || id==ID_GO1) && !app.highContrast) { PaintButton(draw,app.font,app.bold,Scale(5),SURFACE,false,false,hover); return; }
    bool iconOnly=(id>=ID_VIEW_STACKED && id<=ID_VIEW_SINGLE) || (id>=ID_UP0 && id<=ID_UP1) || (id>=ID_BACK0 && id<=ID_FORWARD1) || id==ID_CLOSE_PANE0 || id==ID_CLOSE_PANE1;
    bool band=iconOnly || id>=ID_RIBBON || id==ID_NEW_FOLDER||id==ID_SHELL_COPY||id==ID_CUT||id==ID_SHELL_PASTE||id==ID_RENAME||id==ID_DELETE||id==ID_REFRESH||id==ID_OPEN_TOOLKIT||id==ID_SUPPORT_MENU||id==ID_COMPUTER||id==ID_HOME||id==ID_SPLIT_VIEW||id==ID_TREES||id==ID_TRANSFERS||id==ID_TRANSFER_VIEW||id==ID_FAVORITES||id==ID_COPY_RIGHT||id==ID_COPY_LEFT;
    for(const auto& action:ribbonActions)if(action.id==id)band=true;
    COLORREF fill=primary ? ACCENT : toggled ? TINT : hover || pressed ? HOVER : SURFACE;
    COLORREF edge=primary ? ACCENT : BORDER;
    COLORREF text=primary ? (app.highContrast ? GetSysColor(COLOR_HIGHLIGHTTEXT) : SURFACE) : toggled ? ACCENT : INK;
    if (disabled) { fill=SURFACE; edge=BORDER; text=app.highContrast ? GetSysColor(COLOR_GRAYTEXT) : MUTED; }
    if (pressed && !primary && !disabled) edge=ACCENT;
    if(band) {
        fill=disabled ? SURFACE : (primary||toggled) ? TINT : (hover||pressed) ? HOVER : SURFACE;
        text=disabled ? MUTED : (primary||toggled) ? ACCENT : INK;
        edge=fill;
        if(id>=ID_VIEW_STACKED && id<=ID_VIEW_SINGLE) edge=BORDER; // the three layouts are outlined so they read as one picker
        if(app.highContrast){fill=GetSysColor((primary||toggled)&&!disabled?COLOR_HIGHLIGHT:COLOR_WINDOW);text=GetSysColor(disabled?COLOR_GRAYTEXT:(primary||toggled)?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);edge=fill;}
    }
    // Copy A to B and Copy B to A wear the colour of the pane they copy to (B teal, A navy), like the A and B badges.
    COLORREF glyphTone=ACCENT;
    if(band && !app.highContrast && (id==ID_COPY_RIGHT||id==ID_COPY_LEFT)){glyphTone=id==ID_COPY_RIGHT?RGB(22,122,115):ACCENT;if(!disabled&&primary){text=glyphTone;fill=edge=id==ID_COPY_RIGHT?RGB(224,242,239):TINT;}}
    HBRUSH brush=CreateSolidBrush(fill); HPEN pen=CreatePen(PS_SOLID,1,edge);
    HGDIOBJ oldBrush=SelectObject(draw->hDC,brush),oldPen=SelectObject(draw->hDC,pen),oldFont=SelectObject(draw->hDC,primary && !disabled ? app.bold : app.font);
    RECT r=draw->rcItem; if(band)FillRect(draw->hDC,&r,app.white); RoundRect(draw->hDC,r.left,r.top,r.right-1,r.bottom-1,Scale(5),Scale(5));
    SetBkMode(draw->hDC,TRANSPARENT); SetTextColor(draw->hDC,text);
    bool glyph=ButtonIcon(id)!=ToolbarIcon::Count; RECT label=r;
    if (glyph) { CommandGlyph(draw->hDC,id,iconOnly ? r.left+(r.right-r.left-Scale(20))/2 : r.left+Scale(8),r.top+(r.bottom-r.top-Scale(20))/2,primary||app.highContrast ? text : disabled ? MUTED : glyphTone,!primary&&!disabled&&!app.highContrast); label.left+=Scale(36); label.right-=Scale(8); }
    if(band && !disabled && (primary||toggled)) {
        HBRUSH marker=CreateSolidBrush(text);RECT stripe={r.left+Scale(8),r.bottom-Scale(3),r.right-Scale(8),r.bottom-Scale(1)};
        FillRect(draw->hDC,&stripe,marker);DeleteObject(marker);
    }
    wchar_t caption[160]={}; GetWindowTextW(draw->hwndItem,caption,160);
    if(setting) label.right=r.right-Scale(50);
    if(!iconOnly) DrawTextW(draw->hDC,caption,-1,&label,(glyph ? DT_LEFT : DT_CENTER)|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    if(setting) {
        HDC dc=draw->hDC; const int mid=(r.top+r.bottom)/2,k=Scale(5); RECT track={r.right-Scale(42),mid-Scale(8),r.right-Scale(10),mid+Scale(8)};
        const COLORREF trackFill=app.highContrast?GetSysColor(on?COLOR_HIGHLIGHT:COLOR_WINDOW):disabled?BORDER:on?ACCENT:SURFACE,trackEdge=app.highContrast?GetSysColor(COLOR_WINDOWTEXT):on&&!disabled?ACCENT:MUTED;
        const COLORREF knob=app.highContrast?GetSysColor(on?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):on?SURFACE:MUTED;
        HBRUSH tb=CreateSolidBrush(trackFill),kb=CreateSolidBrush(knob); HPEN tp=CreatePen(PS_SOLID,1,trackEdge); HGDIOBJ ob=SelectObject(dc,tb),op=SelectObject(dc,tp);
        RoundRect(dc,track.left,track.top,track.right,track.bottom,Scale(16),Scale(16)); const int cx=on?track.right-Scale(8):track.left+Scale(8);
        SelectObject(dc,kb); SelectObject(dc,GetStockObject(NULL_PEN)); Ellipse(dc,cx-k,mid-k,cx+k+1,mid+k+1);
        SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(tb); DeleteObject(kb); DeleteObject(tp);
    }
    if (draw->itemState&ODS_FOCUS) { InflateRect(&r,-Scale(3),-Scale(3)); DrawFocusRect(draw->hDC,&r); }
    SelectObject(draw->hDC,oldFont); SelectObject(draw->hDC,oldPen); SelectObject(draw->hDC,oldBrush); DeleteObject(pen); DeleteObject(brush);
}
static void MakeFonts() {
    FreeGlyphFonts();
    HFONT* fonts[]={&app.font,&app.bold,&app.titleFont,&app.small};
    for (HFONT* f:fonts) { if (*f) DeleteObject(*f); *f=nullptr; }
    app.font=UiMakeFont(UiRole::Body,app.dpi);
    app.bold=UiMakeFont(UiRole::Strong,app.dpi);
    app.titleFont=UiMakeFont(UiRole::Section,app.dpi);
    app.small=UiMakeFont(UiRole::Caption,app.dpi);
}
static BOOL CALLBACK UpdateFont(HWND child,LPARAM) { SetFont(child); return TRUE; }
static void AssignSpecialFonts() {
    SetFont(app.title,app.titleFont); SetFont(app.subtitle,app.small); SetFont(app.badge,app.small);
    for (Pane& p:app.panes) { SetFont(p.label,app.bold); SetFont(p.summary,app.small); SetFont(p.space,app.small); SetFont(p.treeLabel,app.small); }
    SetFont(app.current,app.bold); SetFont(app.summary,app.small);
}
static bool MakeFileIcons() {
    HIMAGELIST replacement=BuildFileIcons(static_cast<unsigned>(Scale(18)));
    if (!replacement) return false;
    for (Pane& p:app.panes) {
        if (p.list) ListView_SetImageList(p.list,replacement,LVSIL_SMALL);
        if (p.tree) TreeView_SetImageList(p.tree,replacement,TVSIL_NORMAL);
    }
    HIMAGELIST previous=app.icons; app.icons=replacement;
    if (previous) ImageList_Destroy(previous);
    return true;
}
static HMENU MakeMenu() {
    HMENU menu=CreatePopupMenu(),file=CreatePopupMenu(),commands=CreatePopupMenu(),view=CreatePopupMenu(),help=CreatePopupMenu();
    AppendMenuW(file,MF_STRING,ID_SHELL_OPEN,L"Open selected items\tEnter");
    AppendMenuW(file,MF_STRING,ID_PROPERTIES,L"Windows properties\tAlt+Enter");
    AppendMenuW(file,MF_STRING,ID_DELETE,L"Delete\tDelete");
    AppendMenuW(file,MF_STRING,ID_NEW_FOLDER,L"New folder\tF7"); AppendMenuW(file,MF_STRING,ID_RENAME,L"Rename\tF2");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr); AppendMenuW(file,MF_STRING,ID_NEW_TAB,L"New folder tab\tCtrl+T");
    AppendMenuW(file,MF_STRING,ID_CLOSE_TAB,L"Close folder tab\tCtrl+W");
    AppendMenuW(file,MF_STRING,ID_DUP_TAB,L"Duplicate folder tab\tCtrl+Shift+T");
    AppendMenuW(file,MF_STRING,ID_OPEN_TAB,L"Open folder in new tab\tCtrl+Enter");
    AppendMenuW(file,MF_STRING,ID_SAVE_WORKSPACE,L"Save workspace now");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr); AppendMenuW(file,MF_STRING,ID_EXIT,L"Exit");
    AppendMenuW(commands,MF_STRING,ID_CUT,L"Cut files\tCtrl+X");
    AppendMenuW(commands,MF_STRING,ID_SHELL_COPY,L"Copy files to clipboard\tCtrl+C");
    AppendMenuW(commands,MF_STRING,ID_SHELL_PASTE,L"Paste here\tCtrl+V");
    AppendMenuW(commands,MF_STRING,ID_COPY_PATH,L"Copy selected path");
    AppendMenuW(commands,MF_SEPARATOR,0,nullptr);
    AppendMenuW(commands,MF_STRING,ID_COPY_ACTIVE,L"Copy from active pane\tF5");
    AppendMenuW(commands,MF_STRING,ID_COPY_RIGHT,L"Copy A to B"); AppendMenuW(commands,MF_STRING,ID_COPY_LEFT,L"Copy B to A");
    AppendMenuW(commands,MF_SEPARATOR,0,nullptr); AppendMenuW(commands,MF_STRING,ID_PAUSE,L"Pause / resume job"); AppendMenuW(commands,MF_STRING,ID_CANCEL,L"Cancel job");
    AppendMenuW(commands,MF_STRING,ID_DETAILS,L"Transfer details");
    AppendMenuW(commands,MF_STRING,ID_FAILURES,L"Failed items"); AppendMenuW(commands,MF_STRING,ID_RETRY,L"Retry failed items");
    AppendMenuW(commands,MF_SEPARATOR,0,nullptr); AppendMenuW(commands,MF_STRING,ID_SAFE_REMOVE,L"Safely remove drive...");
    AppendMenuW(commands,MF_STRING,ID_RESTART_ADMIN,L"Restart as administrator");
    AppendMenuW(view,MF_STRING,ID_BACK,L"Back\tAlt+Left"); AppendMenuW(view,MF_STRING,ID_FORWARD,L"Forward\tAlt+Right");
    AppendMenuW(view,MF_STRING,ID_HOME,L"This PC\tAlt+Home");
    AppendMenuW(view,MF_STRING,ID_FAVORITES,L"Favorites");
    AppendMenuW(view,MF_SEPARATOR,0,nullptr);
    AppendMenuW(view,MF_STRING,ID_SPLIT_VIEW,L"Split view\tCtrl+Shift+S");
    AppendMenuW(view,MF_STRING,ID_VIEW_STACKED,L"Stacked panes"); AppendMenuW(view,MF_STRING,ID_VIEW_COLUMNS,L"Side-by-side panes");
    AppendMenuW(view,MF_STRING,ID_VIEW_SINGLE,L"Single pane"); AppendMenuW(view,MF_STRING,ID_TREES,L"Folder trees");
    AppendMenuW(view,MF_STRING,ID_TRANSFERS,L"Transfer panel"); AppendMenuW(view,MF_STRING,ID_SIZES,L"Calculate folder sizes");
    AppendMenuW(view,MF_STRING,ID_LOG_SCALE,L"Logarithmic size graphs");
    AppendMenuW(view,MF_STRING,ID_REFRESH,L"Refresh folders\tCtrl+R"); AppendMenuW(help,MF_STRING,ID_COMPUTER,L"Computer and storage overview"); if(!app.hasWaymarkHome||updater::environment(L"WAYMARK_EDITION")==L"Files") AppendMenuW(help,MF_STRING,ID_FILE_UPDATE,L"Check for WayFile updates..."); AppendMenuW(help,MF_STRING,ID_HELP,L"Help / About\tF1");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(file),L"&File"); AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(commands),L"&Commands");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(view),L"&View"); HMENU tools=CreatePopupMenu();
    if(app.hasWaymarkHome) {
        AppendMenuW(tools,MF_STRING,ID_OPEN_TOOLKIT,L"Open Waymark Home");
        AppendMenuW(tools,MF_SEPARATOR,0,nullptr);
    }
    AppendMenuW(tools,MF_STRING,ID_PROFILES,L"Windows / profile backup...");
    AppendMenuW(tools,MF_STRING,ID_HISTORY,L"Completed transfers...");
    AppendMenuW(tools,MF_STRING,ID_COMPARE,L"Compare folders...");
    AppendMenuW(tools,MF_STRING,ID_CHECKSUMS,L"SHA-256 checksum list...");
    AppendMenuW(tools,MF_STRING,ID_UNDO_RENAME,L"Undo last multi-rename");
    AppendMenuW(tools,MF_STRING,ID_SEARCH,L"Recursive search...\tCtrl+Shift+F");
    AppendMenuW(tools,MF_STRING,ID_STREAMS,L"Inspect selected item's streams...");
    AppendMenuW(tools,MF_STRING,ID_SHADOWS,L"Browse existing shadow copies...");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(tools),L"&Tools");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(help),L"&Help");
    for (HMENU popup:{file,commands,view,tools,help})
        for (int i=0;i<GetMenuItemCount(popup);++i) { UINT id=GetMenuItemID(popup,i); if (id && id!=~0u) MenuIcon(popup,id,false,id); }
    commandMenu=menu;
    return menu;
}
static void CreateControls() {
    app.ribbon=Control(WC_TABCONTROLW,L"Commands",WS_TABSTOP|TCS_SINGLELINE,ID_RIBBON);
    const wchar_t* pages[]={L"Home",L"Inspect",L"Tools",L"Options"};
    for(unsigned i=0;i<4;++i){TCITEMW t={};t.mask=TCIF_TEXT;t.pszText=const_cast<wchar_t*>(pages[i]);TabCtrl_InsertItem(app.ribbon,i,&t);}
    SendMessageW(app.ribbon,TCM_SETPADDING,0,MAKELPARAM(20,4)); SetWindowSubclass(app.ribbon,RibbonTabsFeedback,0,0);
    for(unsigned i=0;i<sizeof(ribbonActions)/sizeof(ribbonActions[0]);++i)app.ribbonButtons[i]=Button(ribbonActions[i].label,ribbonActions[i].id);
    app.preset=Control(L"COMBOBOX",L"Inspection filter",WS_TABSTOP|CBS_DROPDOWNLIST,ID_PRESET);
    const wchar_t* presets[]={L"All items",L"Folders only",L"Files only",L"Hidden and system",L"Files 100 MB or larger"};
    for(auto label:presets)SendMessageW(app.preset,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
    CanvasFrame(app.window,app.highContrast);
    app.title=Control(L"STATIC",L"WayFile",SS_LEFT,0);
    app.subtitle=Control(L"STATIC",L"Browse folders side by side and copy files with verification.",SS_LEFT,0);
    app.badge=Control(L"STATIC",WAYMARK_VERSION_TEXT L"   /   " WAYMARK_ARCH_LABEL,SS_RIGHT,0);
    if (!MakeFileIcons()) { Alert(L"Folder and file icons could not be initialized.",ERROR_NOT_ENOUGH_MEMORY); return; }
    for (unsigned i=0;i<2;++i) {
        Pane& p=app.panes[i];
        p.label=Control(L"STATIC",i ? L"B" : L"A",SS_CENTER|SS_CENTERIMAGE,0);
        p.tabCount=1;
        p.drive=Control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,ID_DRIVE0+static_cast<int>(i));
        p.treeLabel=Control(L"STATIC",L"Folders",SS_LEFT,0);
        p.tree=Control(WC_TREEVIEWW,L"",WS_TABSTOP|TVS_HASBUTTONS|TVS_LINESATROOT|TVS_SHOWSELALWAYS|TVS_DISABLEDRAGDROP|TVS_TRACKSELECT|TVS_FULLROWSELECT,ID_TREE0+static_cast<int>(i));
        Theme(p.tree,L"Explorer",nullptr); TreeView_SetExtendedStyle(p.tree,TVS_EX_DOUBLEBUFFER,TVS_EX_DOUBLEBUFFER);
        TreeView_SetImageList(p.tree,app.icons,TVSIL_NORMAL); TreeView_SetBkColor(p.tree,SURFACE); TreeView_SetTextColor(p.tree,INK);
        p.tabs=Control(WC_TABCONTROLW,L"",WS_TABSTOP|TCS_SINGLELINE|TCS_TOOLTIPS|TCS_FIXEDWIDTH,ID_TABS0+static_cast<int>(i));
        SetWindowSubclass(p.tabs,FolderTabsFeedback,i,0);
        p.plus=Button(L"+",ID_PLUS0+static_cast<int>(i));
        p.close=Button(L"Close",ID_CLOSE_PANE0+static_cast<int>(i));
        p.back=Button(L"Back",ID_BACK0+static_cast<int>(i)); p.forward=Button(L"Forward",ID_FORWARD0+static_cast<int>(i));
        p.up=Button(L"Up",ID_UP0+static_cast<int>(i));
        p.pathEdit=Control(L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,ID_PATH0+static_cast<int>(i)); SendMessageW(p.pathEdit,EM_SETLIMITTEXT,PATH_LIMIT-1,0);
        SetWindowSubclass(p.pathEdit,AddressDisplay,i,0);
        p.go=Button(L"Go",ID_GO0+static_cast<int>(i));
        p.filter=Control(L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,ID_FILTER0+static_cast<int>(i));
        SendMessageW(p.filter,EM_SETLIMITTEXT,127,0);
        SendMessageW(p.filter,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Filter this folder (Enter)"));
        p.list=Control(WC_LISTVIEWW,L"",WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,ID_LIST0+static_cast<int>(i));
        ListView_SetExtendedListViewStyle(p.list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP); Theme(p.list,L"Explorer",nullptr); // a cut-off name, such as a drive label and letter, shows in full on hover
        ListView_SetBkColor(p.list,SURFACE); ListView_SetTextBkColor(p.list,SURFACE); ListView_SetTextColor(p.list,INK);
        ListView_SetImageList(p.list,app.icons,LVSIL_SMALL);
        const wchar_t* labels[]={L"Name",L"Size",L"Visualization",L"Modified",L"Type",L"H",L"R",L"S",L"Access"};
        for (int c=0;c<9;++c) { LVCOLUMNW column={}; column.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT; column.pszText=const_cast<wchar_t*>(labels[c]); column.cx=120; column.fmt=c==1 ? LVCFMT_RIGHT : LVCFMT_LEFT; ListView_InsertColumn(p.list,c,&column); }
        ShowSortArrow(p);
        p.summary=Control(L"STATIC",L"",SS_LEFT|SS_ENDELLIPSIS,0);
        p.space=Control(L"STATIC",L"",SS_LEFT|SS_ENDELLIPSIS,0); SetFont(p.space,app.small);
        p.spaceBar=Control(PROGRESS_CLASSW,L"Storage used",PBS_SMOOTH,0);SendMessageW(p.spaceBar,PBM_SETRANGE32,0,100);ColorProgress(p.spaceBar);
        ReloadDrives(p);
    }
    app.copyRight=Button(BandLabels[BandCopyRight],ID_COPY_RIGHT); app.copyLeft=Button(BandLabels[BandCopyLeft],ID_COPY_LEFT);
    app.folder=Button(BandLabels[BandNewFolder],ID_NEW_FOLDER); app.rename=Button(BandLabels[BandRename],ID_RENAME);
    app.copyFiles=Button(BandLabels[BandCopy],ID_SHELL_COPY); app.cutFiles=Button(BandLabels[BandCut],ID_CUT); app.pasteFiles=Button(BandLabels[BandPaste],ID_SHELL_PASTE); app.deleteFiles=Button(BandLabels[BandDelete],ID_DELETE); app.toolsButton=Button(BandLabels[BandSupportToolkit],ID_OPEN_TOOLKIT);
    app.refresh=Button(BandLabels[BandRefresh],ID_REFRESH); app.help=Button(L"View log",ID_DETAILS);
    app.favorites=Button(BandLabels[BandSupportFavorites],ID_FAVORITES); app.supportMenu=Button(BandLabels[BandSupportMenu],ID_SUPPORT_MENU);
    app.view=Control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST,ID_VIEW);
    const wchar_t* views[]={L"Stacked",L"Side by side",L"Single pane"};
    for (auto text:views) SendMessageW(app.view,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    for(unsigned v=0;v<3;++v)app.layoutViews[v]=Button(views[v],ID_VIEW_STACKED+v);
    app.hasWaymarkHome=WaymarkHomeAvailable();
    MakeMenu(); moreButton=Button(L"More \u25BE",ID_MORE_MENU);
    app.splitView=Button(L"Split view",ID_SPLIT_VIEW); app.trees=Button(BandLabels[BandTrees],ID_TREES); app.transfers=Button(BandLabels[BandTransfers],ID_TRANSFER_VIEW);
    app.sizes=Button(L"Folder sizes",ID_SIZES); app.failures=Button(L"Failures (0)",ID_FAILURES);
    app.retry=Button(L"Retry failed",ID_RETRY); app.computer=Button(BandLabels[BandComputer],ID_HOME);
    app.verify=Control(L"BUTTON",L"Verify copied data",BS_AUTOCHECKBOX|WS_TABSTOP,ID_VERIFY);
    app.logging=Control(L"BUTTON",L"Save transfer log",BS_AUTOCHECKBOX|WS_TABSTOP,ID_LOG);
    SendMessageW(app.verify,BM_SETCHECK,BST_UNCHECKED,0); SendMessageW(app.logging,BM_SETCHECK,BST_CHECKED,0);
    app.current=Control(L"STATIC",L"",SS_LEFT|SS_ENDELLIPSIS,0); // operations report here; empty until there is one
    app.summary=Control(L"STATIC",L"Start a transfer to review its destination and choose how to handle existing files.",SS_LEFT|SS_ENDELLIPSIS,0);
    app.card=Control(L"STATIC",L"",SS_OWNERDRAW,0);
    app.pause=Button(L"Pause",ID_PAUSE); app.cancel=Button(L"Cancel",ID_CANCEL);
    app.sizeService=StartSizeService(app.window); if (!app.sizeService) app.autoSizes=false;
    EnableWindow(app.sizes,app.sizeService);
    JobControls(false); AssignSpecialFonts();
    SetActivePane(0);
    Navigate(0,ComputerLocation,true); Navigate(1,ComputerLocation,true);
    app.tooltip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,app.window,nullptr,app.instance,nullptr);
    if (app.tooltip) { SendMessageW(app.tooltip,TTM_SETMAXTIPWIDTH,0,400); SendMessageW(app.tooltip,TTM_SETDELAYTIME,TTDT_AUTOPOP,12000); }
    Hint(app.copyFiles,L"Copy selected file paths to the Windows clipboard (Ctrl+C)."); Hint(app.cutFiles,L"Cut selected paths (Ctrl+X); Paste reviews a verified move."); Hint(app.pasteFiles,L"Paste copies or verified moves into the active pane's displayed address (Ctrl+V)."); Hint(app.deleteFiles,L"Delete selected items. Use Shift+Delete to delete permanently."); Hint(app.toolsButton,L"Open Waymark Home.");
    Hint(app.copyRight,L"Copy selected items from A to B. Preflight review appears before copying.");
    Hint(app.copyLeft,L"Copy selected items from B to A. Preflight review appears before copying.");
    Hint(app.folder,L"Create a folder in the active workspace (F7)."); Hint(app.rename,L"Rename one selected item (F2).");
    Hint(app.refresh,L"Refresh both workspaces and recalculate enabled folder sizes (Ctrl+R).");
    Hint(app.favorites,L"Open a favorite. Add the current folder with Ctrl+D."); Hint(app.help,L"View the last saved transfer log after a job ends.");
    Hint(app.splitView,L"Turn split view off for one pane, or on to restore the previous split layout (Ctrl+Shift+S). F6 switches panes even when split is off.");
    for(unsigned v=0;v<3;++v)Hint(app.layoutViews[v],v==0?L"Stacked panes":v==1?L"Side-by-side panes":L"Single pane");
    Hint(moreButton,L"More commands: File, Commands, View, Tools and Help (Alt or F10)");
    Hint(app.trees,L"Show or hide folder navigation trees."); Hint(app.transfers,L"Show the ongoing transfer, or open completed transfers from this session.");
    Hint(app.sizes,L"Scan visible folders in the background. Gray >= values are incomplete lower bounds.");
    Hint(app.failures,L"Inspect failed source paths and original destinations. Retry failed starts a reviewed job.");
    Hint(app.computer,L"Open This PC and show connected drives (Alt+Home). Double-click a drive to browse.");
    for (Pane& p:app.panes) { Hint(p.up,L"Open the parent folder (Backspace)."); Hint(p.back,L"Back in this tab (Alt+Left)."); Hint(p.forward,L"Forward in this tab (Alt+Right)."); Hint(p.plus,L"New folder tab (Ctrl+T). Right-click a tab to duplicate or close it."); Hint(p.close,L"Close this pane's current tab (Ctrl+W). Keep at least one tab open."); Hint(p.filter,L"Filter this folder by filename; press Enter. Clear the text and press Enter to show all items."); Hint(p.pathEdit,L"Folder address. Ctrl+L selects it; Enter opens it."); }
    RestoreWorkspace();
    app.driveMask=GetLogicalDrives();
    wchar_t module[PATH_LIMIT]={};
    if (GetModuleFileNameW(nullptr,module,PATH_LIMIT)) app.executableDriveMask=StorageMaskForPath(module);
    // Keep tab addresses, but release the USB working-directory handle.
    wchar_t system[MAX_PATH+1]={};
    UINT systemLength=GetSystemDirectoryW(system,MAX_PATH+1);
    if (systemLength && systemLength<=MAX_PATH) SetCurrentDirectoryW(system);
    HWND dropTargets[]={app.panes[0].list,app.panes[0].tree,app.panes[1].list,app.panes[1].tree,app.window};
    StartShellIntegration(app.window,dropTargets,5,DropFolder,ShowDropFeedback);
    SetTimer(app.window,1,250,nullptr);
}
static void RestartAsAdministrator() {
    if (app.job || app.queuedCount || archiveDialogActive || app.closing) {
        Status(L"Finish active and queued work before restarting WayFile."); return;
    }
    wchar_t path[PATH_LIMIT]={};
    const DWORD length=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(_countof(path)));
    if (!length || length>=_countof(path)) { Status(L"Could not find the WayFile executable."); return; }
    if (!app.preserveSettings && !app.executableStorageLost && !WorkspaceVolumeReadOnly()) SaveCurrentWorkspace();
    SHELLEXECUTEINFOW launch={sizeof(launch)};
    launch.fMask=SEE_MASK_FLAG_NO_UI; launch.hwnd=app.window; launch.lpVerb=L"runas";
    launch.lpFile=path; launch.nShow=SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch)) {
        if (GetLastError()!=ERROR_CANCELLED) Status(L"Could not restart WayFile as administrator.");
        return;
    }
    app.preserveSettings=true; // The replacement will own subsequent workspace saves.
    SendMessageW(app.window,WM_CLOSE,0,0);
}
static void ShowCommandMenu() { RECT r={}; GetWindowRect(moreButton,&r); SetForegroundWindow(app.window); TrackPopupMenu(commandMenu,TPM_RIGHTALIGN|TPM_TOPALIGN|TPM_RIGHTBUTTON,r.right,r.bottom,0,app.window,nullptr); }
static LRESULT CALLBACK WindowProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    switch (message) {
    case WM_SYSCOMMAND: if ((w&0xFFF0)==SC_KEYMENU && l!=L' ' && !app.closing) { ShowCommandMenu(); return 0; } break; // Alt or F10: the More menu (Alt+Space stays the window menu)
    case WM_CREATE: app.window=h; CreateControls(); return app.icons ? 0 : -1;
    case WM_SIZE: Layout(); return 0;
    case WM_LBUTTONDOWN: {
        int x=MulDiv(static_cast<short>(LOWORD(l)),96,static_cast<int>(app.dpi));
        int y=MulDiv(static_cast<short>(HIWORD(l)),96,static_cast<int>(app.dpi));
        if (ViewContains(app.layout.divider,x,y)) app.dragging=1;
        for (unsigned i=0;i<2;++i) if (ViewContains(app.layout.treeDividers[i],x,y)) app.dragging=2+static_cast<int>(i);
        if (app.dragging) { SetCapture(h); return 0; }
        break;
    }
    case WM_MOUSEMOVE:
        if (app.dragging && GetCapture()==h) {
            int x=MulDiv(static_cast<short>(LOWORD(l)),96,static_cast<int>(app.dpi));
            int y=MulDiv(static_cast<short>(HIWORD(l)),96,static_cast<int>(app.dpi));
            if (app.dragging==1) {
                bool stacked=app.views.current==WorkspaceView::Stacked;
                int length=(stacked ? app.layout.body.h : app.layout.body.w)-8;
                int offset=stacked ? y-app.layout.body.y : x-app.layout.body.x;
                if (length>0) app.split=ViewClamp(offset*1000/length,0,1000);
            } else {
                unsigned i=static_cast<unsigned>(app.dragging-2);
                app.treeWidths[i]=ViewClamp(x-app.layout.panes[i].x-6,130,280);
            }
            Layout(); return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (app.dragging) { app.dragging=0; ReleaseCapture(); return 0; }
        break;
    case WM_CAPTURECHANGED: app.dragging=0; return 0;
    case WM_SETCURSOR:
        if (LOWORD(l)==HTCLIENT) {
            POINT at={}; GetCursorPos(&at); ScreenToClient(h,&at);
            int x=MulDiv(at.x,96,static_cast<int>(app.dpi)),y=MulDiv(at.y,96,static_cast<int>(app.dpi));
            bool tree=false; for (const auto& box:app.layout.treeDividers) if (ViewContains(box,x,y)) tree=true;
            if (tree || ViewContains(app.layout.divider,x,y)) {
                SetCursor(LoadCursorW(nullptr,tree || app.views.current==WorkspaceView::Columns ? IDC_SIZEWE : IDC_SIZENS)); return TRUE;
            }
        }
        break;
    case WM_GETMINMAXINFO: {
        auto m=reinterpret_cast<MINMAXINFO*>(l); m->ptMinTrackSize.x=Scale(900); m->ptMinTrackSize.y=Scale(640); return 0;
    }
    case WM_DPICHANGED: {
        app.dpi=HIWORD(w); MakeFonts(); EnumChildWindows(h,UpdateFont,0); AssignSpecialFonts(); MakeFileIcons();
        auto r=reinterpret_cast<RECT*>(l); SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE); return 0;
    }
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
        ReadColors();
        CanvasFrame(h,app.highContrast);
        DeleteObject(app.background); DeleteObject(app.white); DeleteObject(app.tint); DeleteObject(app.stripe);
        app.background=CreateSolidBrush(CANVAS); app.white=CreateSolidBrush(SURFACE); app.tint=CreateSolidBrush(TINT); app.stripe=CreateSolidBrush(STRIPE);
        for (Pane& p:app.panes) {
            ListView_SetBkColor(p.list,SURFACE); ListView_SetTextBkColor(p.list,SURFACE); ListView_SetTextColor(p.list,INK);
            TreeView_SetBkColor(p.tree,SURFACE); TreeView_SetTextColor(p.tree,INK);
        }
        InvalidateRect(app.card,nullptr,FALSE);
        RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_ERASE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p; HDC dc=BeginPaint(h,&p); RECT c; GetClientRect(h,&c);
        HDC mem=CreateCompatibleDC(dc); HBITMAP bitmap=CreateCompatibleBitmap(dc,c.right>0 ? c.right : 1,c.bottom>0 ? c.bottom : 1); HGDIOBJ old=SelectObject(mem,bitmap);
        PaintBackground(mem); BitBlt(dc,p.rcPaint.left,p.rcPaint.top,p.rcPaint.right-p.rcPaint.left,p.rcPaint.bottom-p.rcPaint.top,mem,p.rcPaint.left,p.rcPaint.top,SRCCOPY);
        SelectObject(mem,old); DeleteObject(bitmap); DeleteDC(mem); EndPaint(h,&p); return 0; }
    case WM_MEASUREITEM: {
        auto item=reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (item->CtlType!=ODT_MENU) break;
        item->itemWidth=Scale(28); item->itemHeight=Scale(20); return TRUE; // a 16 DIP icon with room on both sides
    }
    case WM_DRAWITEM: if (reinterpret_cast<DRAWITEMSTRUCT*>(l)->CtlType==ODT_MENU) { // the icon beside a menu item; Windows draws the rest
        auto item=reinterpret_cast<DRAWITEMSTRUCT*>(l); const bool grayed=(item->itemState&ODS_GRAYED)!=0;
        const int size=Scale(16),x=item->rcItem.left+(item->rcItem.right-item->rcItem.left-size)/2,y=item->rcItem.top+(item->rcItem.bottom-item->rcItem.top-size)/2;
        CommandGlyph(item->hDC,static_cast<UINT>(item->itemData),x,y,GetSysColor(grayed ? COLOR_GRAYTEXT : (item->itemState&ODS_SELECTED) && app.highContrast ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT),false,16); // menus use one consistent vector set, including disabled and high contrast
        return TRUE;
    }
        if (reinterpret_cast<DRAWITEMSTRUCT*>(l)->hwndItem==app.card) PaintCard(reinterpret_cast<DRAWITEMSTRUCT*>(l)); else DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORSTATIC: {
        HDC dc=reinterpret_cast<HDC>(w); HWND control=reinterpret_cast<HWND>(l); SetBkMode(dc,TRANSPARENT);
        for (unsigned i=0;i<2;++i) if (control==app.panes[i].label) {
            // Each pane keeps its own colour (A navy, B teal): solid with a white letter when active, a tinted badge when not.
            static HBRUSH solid[2]={CreateSolidBrush(ACCENT),CreateSolidBrush(RGB(22,122,115))},soft[2]={CreateSolidBrush(RGB(230,239,248)),CreateSolidBrush(RGB(224,242,239))};
            if(!app.highContrast){const bool on=i==app.active;SetTextColor(dc,on?RGB(255,255,255):(i?RGB(22,122,115):ACCENT));return reinterpret_cast<LRESULT>(on?solid[i]:soft[i]);}
            SetTextColor(dc,INK); return reinterpret_cast<LRESULT>(i==app.active ? app.tint : app.stripe);
        }
        if (control==app.title || control==app.subtitle || control==app.badge) {
            SetTextColor(dc,control==app.title ? INK : MUTED); return reinterpret_cast<LRESULT>(app.white);
        }
        bool onWhite=control==app.current || control==app.summary || control==app.verify || control==app.logging; // themed check boxes ask here, not WM_CTLCOLORBTN
        for (Pane& p:app.panes) if (control==p.label || control==p.summary || control==p.space || control==p.treeLabel) onWhite=true;
        SetTextColor(dc,control==app.current ? INK : MUTED); return reinterpret_cast<LRESULT>(onWhite ? app.white : app.background);
    }
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(w),INK); SetBkColor(reinterpret_cast<HDC>(w),SURFACE);
        return reinterpret_cast<LRESULT>(app.white);
    case WM_CTLCOLORBTN:
        SetBkMode(reinterpret_cast<HDC>(w),TRANSPARENT); SetTextColor(reinterpret_cast<HDC>(w),INK);
        return reinterpret_cast<LRESULT>((reinterpret_cast<HWND>(l)==app.verify || reinterpret_cast<HWND>(l)==app.logging) ? app.white : app.background);
    case WM_COMMAND: {
        if (app.closing || archiveDialogActive) return 0;
        int id=LOWORD(w),event=HIWORD(w);
        if (id==ID_MORE_MENU && event==BN_CLICKED) { ShowCommandMenu(); return 0; }
        if (l && event!=BN_CLICKED) { wchar_t kind[16]={}; GetClassNameW(reinterpret_cast<HWND>(l),kind,16); if(lstrcmpiW(kind,L"BUTTON")==0) return 0; }
        if ((id==ID_PATH0 || id==ID_PATH1 || id==ID_FILTER0 || id==ID_FILTER1) && (event==EN_SETFOCUS || event==EN_KILLFOCUS)) {
            RECT field={}; GetWindowRect(reinterpret_cast<HWND>(l),&field); MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&field),2); InflateRect(&field,Scale(10),Scale(6)); InvalidateRect(h,&field,FALSE);
        }
        if ((id==ID_PATH0 || id==ID_PATH1) && event==EN_SETFOCUS) SetActivePane(static_cast<unsigned>(id-ID_PATH0));
        else if ((id==ID_FILTER0 || id==ID_FILTER1) && event==EN_SETFOCUS) SetActivePane(static_cast<unsigned>(id-ID_FILTER0));
        else if ((id==ID_DRIVE0 || id==ID_DRIVE1) && event==CBN_SETFOCUS) SetActivePane(static_cast<unsigned>(id-ID_DRIVE0));
        else if (id==ID_GO0 || id==ID_GO1) Go(static_cast<unsigned>(id-ID_GO0));
        else if (id==ID_UP0 || id==ID_UP1) Up(static_cast<unsigned>(id-ID_UP0));
        else if (id==ID_BACK0 || id==ID_BACK1) History(static_cast<unsigned>(id-ID_BACK0),-1);
        else if (id==ID_FORWARD0 || id==ID_FORWARD1) History(static_cast<unsigned>(id-ID_FORWARD0),1);
        else if (id==ID_PLUS0 || id==ID_PLUS1) { unsigned i=static_cast<unsigned>(id-ID_PLUS0); SetActivePane(i); NewTab(i); }
        else if (id==ID_NEW_TAB) NewTab(app.active);
        else if(id==ID_DUP_TAB)DuplicateTab(app.active);
        else if(id==ID_OPEN_TAB)OpenSelectedTab();
        else if(id==ID_CLOSE_PANE0 || id==ID_CLOSE_PANE1){unsigned i=id-ID_CLOSE_PANE0;SetActivePane(i);CloseTab(i);}
        else if(id==ID_PRESET && event==CBN_SELCHANGE){auto& p=app.panes[app.active];p.folders[p.selectedTab].inspection=static_cast<unsigned>(SendMessageW(app.preset,CB_GETCURSEL,0,0));RefreshPane(app.active,false);}
        else if(id==ID_CLEAR_FILTER){auto& p=app.panes[app.active];p.folders[p.selectedTab].filter[0]=0;p.folders[p.selectedTab].inspection=0;SetWindowTextW(p.filter,L"");SendMessageW(app.preset,CB_SETCURSEL,0,0);RefreshPane(app.active,false);}
        else if(id==ID_TOPMOST){app.topmost=!app.topmost;SetWindowPos(h,app.topmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);Layout();}
        else if(id==ID_EXPLORER || id==ID_DISKMGMT || id==ID_DEVICE_MANAGER || id==ID_COMMAND_PROMPT)OpenWindowsUtility(id);
        else if (id==ID_CLOSE_TAB) CloseTab(app.active);
        else if (id==ID_BACK) History(app.active,-1);
        else if (id==ID_FORWARD) History(app.active,1);
        else if(id==ID_SUPPORT_MENU){HMENU menu=BuildSupportMenu();RECT r={};GetWindowRect(app.supportMenu,&r);UINT choice=static_cast<UINT>(TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,0,h,nullptr));DestroyMenu(menu);if(choice)SendMessageW(h,WM_COMMAND,choice,0);}
        else if (id==ID_FAVORITES) Favorites();
        else if (id==ID_ADD_FAVORITE) AddFavorite();
        else if (id==ID_VIEW && event==CBN_SELCHANGE) {
            int selected=static_cast<int>(SendMessageW(app.view,CB_GETCURSEL,0,0));
            if (selected>=0 && selected<=2) SetView(static_cast<WorkspaceView>(selected));
        } else if (id==ID_SPLIT_VIEW) { app.views.ToggleSplit(); Layout(); SetFocus(app.panes[app.active].list); }
        else if (id>=ID_VIEW_STACKED && id<=ID_VIEW_SINGLE) SetView(static_cast<WorkspaceView>(id-ID_VIEW_STACKED));
        else if (id==ID_TREES) {
            app.showTrees=!app.showTrees;
            if (app.showTrees) { SyncTree(0); SyncTree(1); }
            Layout(); SetFocus(app.panes[app.active].list);
        } else if(id==ID_TRANSFER_VIEW){
            if(app.job || CompletedJobCount()){
                if(transferViewObserver)transferViewObserver(app.job!=nullptr);
                else if(app.job){app.showTransfers=true;Layout();SetFocus(app.pause);}
                else RunTool(ToolMode::History);
            }
        } else if (id==ID_TRANSFERS && !app.job) { app.showTransfers=!app.showTransfers; Layout(); }
        else if (id==ID_SIZES && app.sizeService && !app.job) {
            app.autoSizes=!app.autoSizes;
            for (unsigned i=0;i<2;++i) { if (app.autoSizes) BeginSizeScan(i); else { CancelPaneSizes(i); UpdatePaneSummary(app.panes[i]); } }
            Layout();
        } else if (id==ID_COMPUTER) ComputerOverview();
        else if (id==ID_HOME) { Navigate(app.active,ComputerLocation); SetFocus(app.panes[app.active].list); }
        else if (id==ID_FAILURES) ShowFailures();
        else if (id==ID_RETRY) RetryFailures();
        else if (id==ID_SAVE_WORKSPACE) {
            if (app.preserveSettings) UiAsk(h,L"The existing settings file could not be read and is being preserved. Rename Waymark.session to start a new saved workspace.",L"Workspace settings",MB_OK|MB_ICONINFORMATION);
            else if (!SaveCurrentWorkspace()) Alert(L"The workspace could not be saved beside the application.",GetLastError());
            else if (!app.job) Status(L"Workspace saved");
        }
        else if ((id==ID_DRIVE0 || id==ID_DRIVE1) && event==CBN_SELCHANGE) {
            unsigned i=static_cast<unsigned>(id-ID_DRIVE0); wchar_t text[128]={};
            auto selection=SendMessageW(app.panes[i].drive,CB_GETCURSEL,0,0);
            SendMessageW(app.panes[i].drive,CB_GETLBTEXT,static_cast<WPARAM>(selection),reinterpret_cast<LPARAM>(text));
            wchar_t root[]={text[0],L':',L'\\',0}; Navigate(i,root);
        } else if (id==ID_SHELL_COPY) CopySelectionToClipboard();
        else if (id==ID_CUT) CopySelectionToClipboard(true);
        else if (id==ID_DELETE) DeleteSelection((GetKeyState(VK_SHIFT)&0x8000)!=0);
        else if (id==ID_SEARCH) RunTool(ToolMode::Search);
        else if (id==ID_STREAMS) RunTool(ToolMode::Streams);
        else if (id==ID_OPEN_TOOLKIT && app.hasWaymarkHome) LaunchSuiteApplication(h,SuiteApp::Home);
        else if (id==ID_PROFILES) RunTool(ToolMode::Profiles);
        else if (id==ID_SHADOWS) RunTool(ToolMode::Shadows);
        else if (id==ID_HISTORY) RunTool(ToolMode::History);
        else if (id==ID_COMPARE) RunTool(ToolMode::Compare);
        else if (id==ID_CHECKSUMS) RunTool(ToolMode::Checksums);
        else if (id==ID_UNDO_RENAME) UndoRename();
        else if (id==ID_LOG_SCALE) { app.logSizes=!app.logSizes; Layout(); for (Pane& p:app.panes) InvalidateRect(p.list,nullptr,FALSE); }
        else if (id==ID_SHELL_PASTE) PasteFiles();
        else if (id==ID_PASTE_INTO) PasteFiles(true);
        else if (id==ID_SHELL_OPEN) EnterSelection(app.active);
        else if (id==ID_OPEN_WITH) OpenWithSelection();
        else if (id==ID_COMPRESS || id==ID_DECOMPRESS) RunArchive(id==ID_DECOMPRESS);
        else if (id==ID_ACCESS) InspectAccess();
        else if (id==ID_SAFE_REMOVE) SafelyRemoveDrive();
        else if (id==ID_RESTART_ADMIN) RestartAsAdministrator();
        else if (id==ID_PROPERTIES) Properties();
        else if (id==ID_COPY_PATH) CopyPath();
        else if (id==ID_COPY_ACTIVE) StartCopy(app.active);
        else if (id==ID_EXIT) SendMessageW(h,WM_CLOSE,0,0);
        else if (id==ID_COPY_RIGHT) StartCopy(0);
        else if (id==ID_COPY_LEFT) StartCopy(1);
        else if (id==ID_NEW_FOLDER) NewFolder();
        else if (id==ID_RENAME) Rename();
        else if (id==ID_REFRESH) RefreshAll();
        else if(id==ID_FILE_UPDATE){
            if(app.job||app.queuedCount)Status(L"Finish pending transfers before checking for updates.");
            else {Status(L"Checking for WayFile updates...");CheckFileUpdate(h);}
        }
        else if (id==ID_HELP) ShowHelp();
        else if (id==ID_DETAILS) ShowDetails();
        else if (id==ID_PAUSE && app.job && !app.job->canceled) {
            app.paused=!app.paused; if (app.paused) ResetEvent(app.job->pauseEvent); else SetEvent(app.job->pauseEvent);
            SetWindowTextW(app.pause,app.paused ? L"Resume" : L"Pause");
            Status(app.paused ? L"Paused - completed files are safe" : L"Resuming transfer...");
            if (app.haveStats) ShowJobStats(app.stats); else RefreshCard(); // the worker sends nothing while paused: card and taskbar show the pause now
        } else if (id==ID_CANCEL && app.job) {
            InterlockedExchange(&app.job->canceled,1); SetEvent(app.job->pauseEvent);
            EnableWindow(app.cancel,FALSE); EnableWindow(app.pause,FALSE); Status(L"Canceling after the current safe stopping point...");
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        if (app.closing) return 0;
        for(unsigned i=0;i<2;++i)if(reinterpret_cast<HWND>(w)==app.panes[i].tabs){
            Pane& p=app.panes[i];POINT at={static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};
            if(at.x==-1 && at.y==-1){RECT r={};TabCtrl_GetItemRect(p.tabs,p.selectedTab,&r);at={r.left,r.bottom};ClientToScreen(p.tabs,&at);}
            else {TCHITTESTINFO hit={};hit.pt=at;ScreenToClient(p.tabs,&hit.pt);int n=TabCtrl_HitTest(p.tabs,&hit);if(n>=0)SwitchTab(i,static_cast<unsigned>(n));}
            SetActivePane(i);TrackCommandMenu(BuildTabMenu(!listingRuns[i],p.tabCount>1),at);return 0;
        }
        for (unsigned i=0;i<2;++i) if (reinterpret_cast<HWND>(w)==app.panes[i].list) {
            POINT point={static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};RECT row={};bool keep=false;
            if (point.x==-1 && point.y==-1) { // Shift+F10 or the Menu key: open beside the selected row without covering it
                HWND list=app.panes[i].list; int at=ListView_GetNextItem(list,-1,LVNI_FOCUSED|LVNI_SELECTED); if (at<0) at=ListView_GetNextItem(list,-1,LVNI_SELECTED);
                keep=at>=0 && ListView_EnsureVisible(list,at,FALSE) && ListView_GetItemRect(list,at,&row,LVIR_BOUNDS);
                if (keep) { MapWindowPoints(list,nullptr,reinterpret_cast<POINT*>(&row),2); point={row.left+Scale(40),row.bottom}; }
                else { GetWindowRect(list,&row); point={row.left+Scale(30),row.top+Scale(35)}; }
            }
            FileContextMenu(i,point,keep ? &row : nullptr); return 0;
        }
        break;
    }
    case WM_IMPORTED_FILES: {
        if(archiveDialogActive){FreeImportedFiles(reinterpret_cast<ImportedFiles*>(l));Status(L"Finish the archive operation before starting a transfer.");return 0;}
        auto packet=reinterpret_cast<ImportedFiles*>(l);
        if (packet && app.shellDragging && !app.closing) {
            if (!app.pendingDrop) app.pendingDrop=packet; else FreeImportedFiles(packet);
            return 0;
        }
        if (packet && !app.closing) ImportFiles(packet->files,packet->destination);
        FreeImportedFiles(packet); return 0;
    }
    case WM_NOTIFY: {
        auto n=reinterpret_cast<NMHDR*>(l);
        if(n->hwndFrom==app.ribbon && n->code==TCN_SELCHANGE){app.ribbonPage=static_cast<unsigned>(TabCtrl_GetCurSel(app.ribbon));Layout();return 0;}
        if (app.closing && n->code!=TVN_DELETEITEMW) return 0;
        for(Pane& p:app.panes)if(n->code==TTN_GETDISPINFOW && n->hwndFrom==TabCtrl_GetToolTips(p.tabs)){
            auto tip=reinterpret_cast<NMTTDISPINFOW*>(l);if(n->idFrom<p.tabCount)tip->lpszText=const_cast<wchar_t*>(p.folders[n->idFrom].history.Current());return 0;
        }
        for (unsigned i=0;i<2;++i) if (n->hwndFrom==app.panes[i].tree) {
            Pane& p=app.panes[i];
            if (n->code==TVN_DELETEITEMW) {
                auto item=reinterpret_cast<NMTREEVIEWW*>(l);
                auto data=reinterpret_cast<TreeFolder*>(item->itemOld.lParam);
                if (data) { Release(data->path); Release(data); if (p.treeNodes) --p.treeNodes; }
            } else if (n->code==TVN_ITEMEXPANDINGW) {
                auto item=reinterpret_cast<NMTREEVIEWW*>(l);
                if (item->action==TVE_EXPAND) LoadTreeFolder(p,item->itemNew.hItem);
            } else if (n->code==TVN_SELCHANGEDW && !p.syncingTree) {
                auto item=reinterpret_cast<NMTREEVIEWW*>(l);
                auto data=reinterpret_cast<TreeFolder*>(item->itemNew.lParam);
                if (data) {
                    auto path=Duplicate(data->path);
                    if (path) { if (!Navigate(i,path)) SyncTree(i); Release(path); }
                    SetActivePane(i);
                }
            } else if (n->code==NM_CUSTOMDRAW && !app.highContrast) return DrawTreeSelection(reinterpret_cast<NMTVCUSTOMDRAW*>(l),p);
            else if (n->code==NM_SETFOCUS) SetActivePane(i);
            return 0;
        }
        for (unsigned i=0;i<2;++i) if (n->hwndFrom==app.panes[i].tabs) {
            if (n->code==NM_SETFOCUS) SetActivePane(i);
            if (n->code==TCN_SELCHANGE) SwitchTab(i,static_cast<unsigned>(TabCtrl_GetCurSel(app.panes[i].tabs)));
        }
        for (unsigned i=0;i<2;++i) if (n->hwndFrom==app.panes[i].list) {
            if (n->code==LVN_GETEMPTYMARKUP) {
                auto empty=reinterpret_cast<NMLVEMPTYMARKUP*>(l); Pane& p=app.panes[i]; empty->dwFlags=EMF_CENTERED;
                const wchar_t* text=p.unavailable ? L"Folder unavailable\nReconnect the drive, or enter another folder address." :
                    p.computer ? (p.folders[p.selectedTab].filter[0] ? L"No matching drives\nClear the filter and press Enter." : L"No connected drives\nConnect storage and choose Refresh.") :
                    p.listingState!=ListingState::Complete ? L"Listing incomplete\nRefresh to try reading this folder again." :
                    (p.folders[p.selectedTab].filter[0] || p.folders[p.selectedTab].inspection) ? L"No items match the current filters\nClear filters to show all items." : L"This folder is empty\nDrop files here or paste copies with Ctrl+V.";
                CopyText(empty->szMarkup,L_MAX_URL_LENGTH,text); return TRUE;
            }
            if (n->code==NM_CUSTOMDRAW) return DrawSizeBar(reinterpret_cast<NMLVCUSTOMDRAW*>(l),app.panes[i]);
            if (n->code==NM_SETFOCUS || n->code==NM_CLICK) SetActivePane(i);
            if (n->code==NM_DBLCLK) { SetActivePane(i); EnterSelection(i); }
            if (n->code==LVN_BEGINDRAG && !app.shellDragging) {
                SetActivePane(i); auto files=SelectedPaths(i);
                if (!files.count && ListView_GetSelectedCount(app.panes[i].list)>MaxSelection) UiAsk(h,SelectionHint(MaxSelection+1,nullptr),L"Drag files",MB_OK|MB_ICONINFORMATION);
                app.shellDragging=true;
                if (files.count && !DragShellFiles(files)) UiAsk(h,L"File dragging requires the Windows OLE service. Clipboard copy/paste is also available.",L"Windows drag and drop",MB_OK|MB_ICONINFORMATION);
                app.shellDragging=false; FreeShellPaths(files);
                if (app.pendingDrop) { auto pending=app.pendingDrop; app.pendingDrop=nullptr; if (!PostMessageW(h,WM_IMPORTED_FILES,0,reinterpret_cast<LPARAM>(pending))) FreeImportedFiles(pending); }
            }
            if (n->code==LVN_ITEMCHANGED) UpdatePaneSummary(app.panes[i]);
            if (n->code==LVN_COLUMNCLICK) {
                auto click=reinterpret_cast<NMLISTVIEW*>(l); Pane& p=app.panes[i];
                if (click->iSubItem>=0 && (click->iSubItem==0 || click->iSubItem==1 || click->iSubItem==3 || (p.computer && click->iSubItem==2))) {
                    unsigned column=static_cast<unsigned>(click->iSubItem);
                    p.descending=p.sortColumn==column ? !p.descending : column==1; p.sortColumn=column;
                    ListView_SortItems(p.list,SortEntries,reinterpret_cast<LPARAM>(&p)); ShowSortArrow(p);
                }
            }
        }
        return 0;
    }
    case WM_SIZE_BATCH: {
        auto batch=reinterpret_cast<SizeBatch*>(l);
        if (batch->pane<2) {
            Pane& p=app.panes[batch->pane];
            if (batch->generation==p.sizeGeneration && !app.closing) {
                for (unsigned i=0;i<batch->count && i<32;++i) {
                    const auto& result=batch->results[i];
                    int row=FindSizedRow(p,result.name); auto entry=row>=0 ? GetEntry(p,row) : nullptr;
                    if (!entry || !(entry->attributes&FILE_ATTRIBUTE_DIRECTORY)) continue;
                    entry->size=result.bytes; entry->sizeState=result.state;
                    if (entry->size>p.largestSize) p.largestSize=entry->size;
                    wchar_t number[48],size[64]={}; SizeText(number,48,result.bytes);
                    if (result.state==FolderSizeState::Partial) { CopyText(size,64,L">= "); p.sizeIncomplete=true; }
                    lstrcatW(size,number); ListView_SetItemText(p.list,row,1,size);
                }
                if (p.sortColumn==1) ListView_SortItems(p.list,SortEntries,reinterpret_cast<LPARAM>(&p));
                if (batch->finished) CompletePaneSizes(batch->pane);
                InvalidateRect(p.list,nullptr,FALSE);
            }
        }
        Release(batch); return 0;
    }
    case WM_JOB_FINISHED:
        if (app.job && w==app.job->id) FinishTransfer();
        return 0;
    case WM_DEVICECHANGE: DeviceChange(w,l); return TRUE;
    case WM_TIMER:
        if(w==UpdateTimer){if(!app.job&&!app.queuedCount){Status(L"");FileUpdateResult(h);}return 0;}
        if(w==6){PollDirectoryListings();return 0;}
        if (app.cutSequence && GetClipboardSequenceNumber()!=app.cutSequence) { app.cutSequence=0; for (Pane& pane:app.panes) ListView_SetItemState(pane.list,-1,0,LVIS_CUT); }
        if (w==1) {
            if (!app.closing) StorageTick();
            if(!archiveDialogActive)FinishTransfer();
            for (unsigned i=0;i<2;++i) if (app.panes[i].sizesRunning && SizeScanFinished(i,app.panes[i].sizeGeneration)) CompletePaneSizes(i);
            if (app.closing && SizeServiceStopped()) DestroyWindow(h);
        }
        return 0;
    case WM_JOB_CONFLICT: {
        auto request=reinterpret_cast<ConflictRequest*>(l);
        if (app.job && !app.job->canceled) AskConflict(request);
        SetEvent(request->answered); return 0;
    }
    case WM_JOB_REVIEW: {
        auto j=reinterpret_cast<Job*>(l);
        if (j==app.job && !j->canceled) ReviewJob(j);
        SetEvent(j->reviewEvent); return 0;
    }
    case WM_JOB_UPDATE: {
        auto u=reinterpret_cast<JobUpdate*>(l);
        if (!app.job || u->jobId!=app.job->id) { Release(u); return 0; }
        wchar_t text[256],a[32],b[32],c[32]; Number(a,32,u->copied); Number(b,32,u->skipped); Number(c,32,u->errors);
        if (u->scanning) {
            wchar_t files[32],size[48],collisions[32]; Number(files,32,u->plannedFiles); SizeText(size,48,u->plannedBytes); Number(collisions,32,u->collisions);
            wsprintfW(text,L"Scanning: %s files / %s / %s collisions so far",files,size,collisions);
        } else wsprintfW(text,L"%s copied   /   %s skipped   /   %s errors",a,b,c);
        if (u->scanning) SetWindowTextW(app.summary,text); else ShowJobStats(*u);
        if (!app.paused && !app.job->canceled) Status(u->current);
        Release(u); return 0;
    }
    case WM_CLOSE:
        if(archiveDialogActive){Status(L"Cancel or finish the archive operation before closing WayFile.");return 0;}
        if (app.shellDragging) return 0;
        FinishTransfer(false);
        if (app.job) { UiAsk(h,L"Cancel the transfer and wait for it to stop before closing WayFile.",L"Transfer in progress",MB_OK|MB_ICONINFORMATION); return 0; }
        if (app.queuedCount && !app.closing) {
            if (UiAsk(h,L"Transfers waiting in the queue have not started. Close and discard them?",L"Queued transfers",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return 0;
            while (app.queuedCount) FreeJob(app.queued[--app.queuedCount]);
        }
        if (!app.closing) {
            if (!app.preserveSettings && !app.executableStorageLost && !WorkspaceVolumeReadOnly() && !SaveCurrentWorkspace())
                Alert(L"The workspace could not be saved beside the application.",GetLastError());
            app.closing=true; for (unsigned i=0;i<2;++i){CancelListing(i);CancelPaneSizes(i);}
            StopSizeService(); Status(L"Closing - waiting for background folder scans to stop");
        }
        if (SizeServiceStopped()) DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        CancelListing(0);CancelListing(1);CancelTreeListings();
        StopShellIntegration();
        KillTimer(h,1);
        { MSG pending={};
          while (PeekMessageW(&pending,h,WM_IMPORTED_FILES,WM_IMPORTED_FILES,PM_REMOVE)) FreeImportedFiles(reinterpret_cast<ImportedFiles*>(pending.lParam));
          while (PeekMessageW(&pending,h,WM_SIZE_BATCH,WM_SIZE_BATCH,PM_REMOVE)) Release(reinterpret_cast<void*>(pending.lParam));
          while (PeekMessageW(&pending,h,WM_JOB_UPDATE,WM_JOB_UPDATE,PM_REMOVE)) Release(reinterpret_cast<void*>(pending.lParam)); }
        FreeFailures(app.failed); app.failed=nullptr; FreeImportedFiles(app.pendingDrop); app.pendingDrop=nullptr; FreeCompletedJobs();
        for (Pane& p:app.panes) { p.syncingTree=true; TreeView_DeleteAllItems(p.tree); ResetEntries(p); for (auto& tab:p.folders) tab.history.Clear(); }
        ClearRenameReview(lastRename.reviewed);Release(lastRename.directory);lastRename.directory=nullptr;
        for (unsigned i=0;i<app.bookmarkCount;++i) Release(app.bookmarks[i]);
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,message,w,l);
}
static LRESULT CALLBACK TreeTestProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    if (message==WM_NOTIFY) return WindowProc(h,message,w,l);
    return DefWindowProcW(h,message,w,l);
}
// Every item has an icon and no separator starts or ends a menu.
static bool MenuIconsComplete(HMENU m){
    const int count=GetMenuItemCount(m);
    for(int i=0;i<count;++i){
        MENUITEMINFOW info={sizeof(info)};info.fMask=MIIM_FTYPE|MIIM_BITMAP|MIIM_DATA|MIIM_SUBMENU;GetMenuItemInfoW(m,static_cast<UINT>(i),TRUE,&info);
        if(info.fType&MFT_SEPARATOR){if(i==0||i==count-1)return false;continue;}
        if(info.hbmpItem!=HBMMENU_CALLBACK||ButtonIcon(static_cast<UINT>(info.dwItemData))==ToolbarIcon::Count)return false;
        if(info.hSubMenu&&!MenuIconsComplete(info.hSubMenu))return false;
    }
    return count>0;
}
// File and drive menus: grouped, every item has its ribbon icon, and items that cannot run now are grayed.
bool TestFileMenus(){
    bool ok=true;
    auto state=[](HMENU m,UINT id){return GetMenuState(m,id,MF_BYCOMMAND);};
    auto enabled=[&](HMENU m,UINT id){UINT s=state(m,id);return s!=0xFFFFFFFFu && !(s&MF_GRAYED);};
    auto grayed=[&](HMENU m,UINT id){UINT s=state(m,id);return s!=0xFFFFFFFFu && (s&MF_GRAYED);};
    auto label=[](HMENU m,UINT id){wchar_t text[64]={};GetMenuStringW(m,id,text,64,MF_BYCOMMAND);return std::wstring(text);};
    auto data=[](HMENU m,UINT id){MENUITEMINFOW info={sizeof(info)};info.fMask=MIIM_DATA;GetMenuItemInfoW(m,id,FALSE,&info);return static_cast<UINT>(info.dwItemData);};
    auto icons=[](HMENU m){return MenuIconsComplete(m);};
    FileMenuState s={};s.selected=1;s.folderSelected=true;s.pair=true;
    HMENU m=BuildFileMenu(s);
    ok=ok && enabled(m,ID_COMPRESS) && grayed(m,ID_DECOMPRESS) && ButtonIcon(ID_COMPRESS)==ToolbarIcon::Compress && ButtonIcon(ID_DECOMPRESS)==ToolbarIcon::Extract;
    ok=ok && icons(m) && enabled(m,ID_SHELL_OPEN) && enabled(m,ID_OPEN_TAB) && enabled(m,ID_COPY_ACTIVE) && label(m,ID_COPY_ACTIVE)==L"Copy to pane B\tF5" && data(m,ID_COPY_ACTIVE)==ID_COPY_RIGHT;
    ok=ok && enabled(m,ID_PASTE_INTO) && data(m,ID_PASTE_INTO)==ID_SHELL_PASTE;
    ok=ok && label(m,ID_SHELL_PASTE)==L"Paste here\tCtrl+V" && label(m,ID_DELETE)==L"Delete\tDelete";
    for(UINT id:{ID_SEARCH,ID_COMPARE,ID_CHECKSUMS,ID_STREAMS,ID_ACCESS,ID_SHADOWS,ID_EXPLORER,ID_ADD_FAVORITE,ID_REFRESH,ID_PROPERTIES,ID_COPY_PATH})ok=ok && enabled(m,id);
    DestroyMenu(m);
    s.selected=0;s.folderSelected=false;m=BuildFileMenu(s);
    for(UINT id:{ID_COMPRESS,ID_DECOMPRESS,ID_SHELL_OPEN,ID_OPEN_TAB,ID_SHELL_COPY,ID_CUT,ID_COPY_ACTIVE,ID_RENAME,ID_DELETE,ID_STREAMS,ID_ACCESS})ok=ok && grayed(m,id);
    for(UINT id:{ID_SHELL_PASTE,ID_NEW_FOLDER,ID_COPY_PATH,ID_REFRESH,ID_PROPERTIES})ok=ok && enabled(m,id);
    ok=ok && state(m,ID_PASTE_INTO)==0xFFFFFFFFu;
    DestroyMenu(m);
    s.selected=1;m=BuildFileMenu(s);ok=ok && enabled(m,ID_COMPRESS) && enabled(m,ID_DECOMPRESS) && state(m,ID_PASTE_INTO)==0xFFFFFFFFu;DestroyMenu(m); // one file: no paste-into
    m=MakeMenu();for(int i=0;i<GetMenuItemCount(m);++i)ok=ok && icons(GetSubMenu(m,i));
    ok=ok && label(GetSubMenu(m,0),ID_DELETE)==L"Delete\tDelete" && label(GetSubMenu(m,1),ID_SHELL_PASTE)==L"Paste here\tCtrl+V";
    DestroyMenu(m); commandMenu=nullptr;
    s.selected=2;s.job=true;m=BuildFileMenu(s);
    for(UINT id:{ID_COMPRESS,ID_DECOMPRESS,ID_CUT,ID_SHELL_PASTE,ID_COPY_ACTIVE,ID_RENAME,ID_NEW_FOLDER,ID_DELETE,ID_SEARCH})ok=ok && grayed(m,id);
    ok=ok && enabled(m,ID_SHELL_COPY) && grayed(m,ID_OPEN_TAB);
    DestroyMenu(m);
    s.job=false;s.pair=false;s.active=1;m=BuildFileMenu(s);
    ok=ok && grayed(m,ID_COPY_ACTIVE) && label(m,ID_COPY_ACTIVE)==L"Copy to pane A\tF5" && data(m,ID_COPY_ACTIVE)==ID_COPY_LEFT;
    DestroyMenu(m);
    FileMenuState drive={};drive.computer=true;drive.selected=1;m=BuildFileMenu(drive);
    ok=ok && icons(m) && enabled(m,ID_SAFE_REMOVE) && enabled(m,ID_DISKMGMT) && state(m,ID_SHELL_COPY)==0xFFFFFFFFu && state(m,ID_DELETE)==0xFFFFFFFFu;
    DestroyMenu(m);
    drive.selected=0;m=BuildFileMenu(drive);
    ok=ok && grayed(m,ID_SAFE_REMOVE) && grayed(m,ID_SHELL_OPEN) && enabled(m,ID_REFRESH);
    DestroyMenu(m);
    m=BuildTabMenu(true,true);ok=ok && icons(m) && enabled(m,ID_CLOSE_TAB);DestroyMenu(m);
    m=BuildTabMenu(false,false);ok=ok && grayed(m,ID_NEW_TAB) && grayed(m,ID_CLOSE_TAB);DestroyMenu(m);
    return ok;
}
// The sorted column shows its arrow, and a selection over the limit is named as such.
bool TestListCues(){
    HWND list=CreateWindowW(WC_LISTVIEWW,L"",WS_POPUP|LVS_REPORT,0,0,400,200,nullptr,nullptr,nullptr,nullptr); if(!list)return false;
    for(int c=0;c<3;++c){LVCOLUMNW column={};column.mask=LVCF_WIDTH|LVCF_FMT;column.cx=100;column.fmt=c==1?LVCFMT_RIGHT:LVCFMT_LEFT;ListView_InsertColumn(list,c,&column);}
    auto fmt=[&](int c){HDITEMW item={};item.mask=HDI_FORMAT;Header_GetItem(ListView_GetHeader(list),c,&item);return item.fmt;};
    Pane p={};p.list=list;p.sortColumn=1;p.descending=true;ShowSortArrow(p);
    bool ok=(fmt(1)&HDF_SORTDOWN) && !(fmt(1)&HDF_SORTUP) && (fmt(1)&HDF_RIGHT) && !(fmt(0)&(HDF_SORTUP|HDF_SORTDOWN));
    p.sortColumn=0;p.descending=false;ShowSortArrow(p);
    ok=ok && (fmt(0)&HDF_SORTUP) && !(fmt(1)&(HDF_SORTUP|HDF_SORTDOWN)) && (fmt(1)&HDF_RIGHT);
    DestroyWindow(list);
    const wchar_t* none=L"none";
    return ok && SelectionHint(MaxSelection,none)==none && SelectionHint(1,none)==none && wcsstr(SelectionHint(MaxSelection+1,none),L"4,096");
}
// After a transfer the card keeps its result and shows a newer status message under it; a paused card shows no stale figures.
bool TestTransferCardText(){
    auto saved=static_cast<App*>(Allocate(sizeof(App)));if(!saved)return false;memcpy(saved,&app,sizeof(App));app={};
    app.current=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,10,10,nullptr,nullptr,nullptr,nullptr);
    app.stats.plannedBytes=app.stats.completedBytes=1000000;app.stats.activeMilliseconds=2000;app.haveStats=true;
    CopyText(app.result,1400,L"Transfer complete | To: D:\\Backup");Status(app.result);
    auto card=TransferCard(1000);bool ok=card.title==L"Transfer complete" && card.detail==L"To: D:\\Backup";
    Status(L"Path copied: D:\\Backup\\note.txt");card=TransferCard(1000);
    ok=ok && card.title==L"Transfer complete" && card.detail==L"Path copied: D:\\Backup\\note.txt" && card.permille==1000;
    Job job={};app.job=&job;app.paused=true;app.stats.plannedBytes=4000000;card=TransferCard(1000);
    bool pausedFigures=false;for(const auto& f:card.figures){if(f.label==std::wstring(L"Time left"))pausedFigures=f.value==L"Paused";if(f.label==std::wstring(L"Speed"))ok=ok && f.value==L"-";}
    ok=ok && pausedFigures;
    DestroyWindow(app.current);memcpy(&app,saved,sizeof(App));Release(saved);return ok;
}
// Folder sizes find their row fast in a 30,000-row folder and by exact name; waiting keeps WM_QUIT.
bool TestSizeLookupAndWait(){
    HWND list=CreateWindowW(WC_LISTVIEWW,L"",WS_POPUP|LVS_REPORT,0,0,400,200,nullptr,nullptr,nullptr,nullptr); if(!list)return false;
    LVCOLUMNW column={};column.mask=LVCF_WIDTH;column.cx=100;ListView_InsertColumn(list,0,&column);
    const int rows=30000; std::vector<FileEntry> entries(rows+2);
    for(int i=0;i<rows+2;++i){
        if(i<rows)wsprintfW(entries[i].name,L"amd64_component_%05d",i);else CopyText(entries[i].name,260,i==rows?L"Case":L"case");
        LVITEMW item={};item.mask=LVIF_TEXT|LVIF_PARAM;item.iItem=i;item.pszText=entries[i].name;item.lParam=reinterpret_cast<LPARAM>(&entries[i]);ListView_InsertItem(list,&item);
    }
    Pane p={};p.list=list;bool ok=true;
    const ULONGLONG began=GetTickCount64();
    for(int i=0;i<2048;++i)ok=ok && FindSizedRow(p,entries[i].name)==i;
    const ULONGLONG elapsed=GetTickCount64()-began; // was about 5 s: every lookup scanned from the top
    ok=ok && elapsed<1000 && FindSizedRow(p,L"case")==rows+1 && FindSizedRow(p,L"Case")==rows && FindSizedRow(p,L"missing")==-1;
    DestroyWindow(list);
    PostQuitMessage(7); MSG quit={};
    ok=ok && !PumpFor(10) && PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE) && quit.wParam==7 && PumpFor(1);
    return ok;
}
static int transferObserved=-1;
static void ObserveTransferView(bool running){transferObserved=running?1:0;}
bool TestCommandAndDriveSorting(){
    auto saved=static_cast<App*>(Allocate(sizeof(App)));if(!saved)return false;memcpy(saved,&app,sizeof(App));app={};
    FileEntry x={},y={};CopyText(x.name,260,L"C:\\");CopyText(y.name,260,L"D:\\");x.capacity=1000;x.used=100;x.sizeState=FolderSizeState::Complete;y.capacity=100;y.used=50;y.sizeState=FolderSizeState::Complete;
    Pane p={};p.computer=true;p.sortColumn=1;p.descending=true;
    bool ok=SortEntries((LPARAM)&x,(LPARAM)&y,(LPARAM)&p)<0;p.sortColumn=3;p.descending=false;ok=ok&&SortEntries((LPARAM)&x,(LPARAM)&y,(LPARAM)&p)>0;
    p.sortColumn=2;ok=ok&&SortEntries((LPARAM)&x,(LPARAM)&y,(LPARAM)&p)<0;
    transferViewObserver=ObserveTransferView;transferObserved=-1;WindowProc(nullptr,WM_COMMAND,ID_TRANSFER_VIEW,0);ok=ok&&transferObserved==-1;
    Job running={};app.job=&running;WindowProc(nullptr,WM_COMMAND,ID_TRANSFER_VIEW,0);ok=ok&&transferObserved==1;
    app.job=nullptr;Job completed={};completed.sourceLabel=const_cast<wchar_t*>(L"Fixture source");completed.destinationLabel=const_cast<wchar_t*>(L"Fixture destination");RememberCompletedJob(&completed);transferObserved=-1;WindowProc(nullptr,WM_COMMAND,ID_TRANSFER_VIEW,0);ok=ok&&transferObserved==0;
    completed.canceled=1;RememberCompletedJob(&completed);transferObserved=-1;WindowProc(nullptr,WM_COMMAND,ID_TRANSFER_VIEW,0);ok=ok&&transferObserved==0;
    transferViewObserver=nullptr;FreeCompletedJobs();
    HWND main=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,10,10,nullptr,nullptr,nullptr,nullptr);
    HWND child=CreateWindowW(L"BUTTON",L"",WS_CHILD,0,0,1,1,main,nullptr,nullptr,nullptr);
    HWND overview=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,10,10,main,nullptr,nullptr,nullptr);app.window=main;
    ok=ok && main && child && overview && MainOwnsMessage(child,child) && !MainOwnsMessage(overview,overview) && !MainOwnsMessage(child,overview);
    if(overview)DestroyWindow(overview);if(main)DestroyWindow(main);
    memcpy(&app,saved,sizeof(App));Release(saved);return ok;
}
bool TestNativeFolderTree(const wchar_t* fixtureRoot) {
    INITCOMMONCONTROLSEX controls={sizeof(controls),ICC_TREEVIEW_CLASSES};
    if (!InitCommonControlsEx(&controls)) return false;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc={}; wc.lpfnWndProc=TreeTestProc; wc.hInstance=instance; wc.lpszClassName=L"WaymarkTreeTest";
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    auto root=Join(fixtureRoot,L"tree-navigation"),child=root ? Join(root,L"Folder-\u015f") : nullptr;
    auto nested=child ? Join(child,L"nested") : nullptr;
    bool ok=root && child && nested && CreateDirectoryW(root,nullptr) && CreateDirectoryW(child,nullptr) && CreateDirectoryW(nested,nullptr);
    HWND host=ok ? CreateWindowW(wc.lpszClassName,L"",0,0,0,400,300,nullptr,nullptr,instance,nullptr) : nullptr;
    Pane& p=app.panes[0];
    if (host) {
        p.syncingTree=true;
        p.tree=CreateWindowW(WC_TREEVIEWW,L"",WS_CHILD|TVS_HASBUTTONS,0,0,300,200,host,nullptr,instance,nullptr);
        HTREEITEM node=p.tree ? TreeNode(p,TVI_ROOT,L"Fixture",root) : nullptr;
        ok=node && p.treeNodes==1;
        if (ok) {
            TreeView_Expand(p.tree,node,TVE_EXPAND);
            HTREEITEM second=FindTreePath(p,TreeView_GetChild(p.tree,node),child);
            ok=second && p.treeNodes==2 && TreeData(p,node)->loaded && !TreeData(p,second)->loaded;
            if (ok) {
                TreeView_Expand(p.tree,second,TVE_EXPAND);
                ok=FindTreePath(p,TreeView_GetChild(p.tree,second),nested) && p.treeNodes==3;
                LoadTreeFolder(p,node); LoadTreeFolder(p,second); ok=ok && p.treeNodes==3;
            }
        }
        TreeView_DeleteAllItems(p.tree); ok=ok && p.treeNodes==0;
        node=TreeNode(p,TVI_ROOT,L"Canceled fixture",root);
        if(node){
            auto data=TreeData(p,node);data->loaded=true;TreeNote(p,node,L"Loading folders...");
            auto pending=std::make_shared<DirectoryListing>();pending->path=root;
            treeRuns.push_back({pending,0,node,data->serial});CancelTreeListings();
            bool retry=!data->loaded&&!TreeView_GetChild(p.tree,node)&&pending->cancelled&&treeRuns.empty();
            if(!retry)ReportSelfTestDetail(L"DETAIL: canceled tree listing left a surviving node permanently loading.\r\n");
            LoadTreeFolder(p,node);ok=ok&&retry&&FindTreePath(p,TreeView_GetChild(p.tree,node),child);
        }else ok=false;
        TreeView_DeleteAllItems(p.tree);ok=ok&&p.treeNodes==0;
        DestroyWindow(host); p.tree=nullptr; p.syncingTree=false;
    } else ok=false;
    Release(root); Release(child); Release(nested); return ok;
}
// Exercise native folder lists and tab histories only against disposable fixtures.
bool TestNativeFolderTabs(const wchar_t* fixtureRoot) {
    auto saved=static_cast<App*>(Allocate(sizeof(App)));if(!saved)return false;
    memcpy(saved,&app,sizeof(App));app={};
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES|ICC_TAB_CLASSES};bool ok=InitCommonControlsEx(&common)!=FALSE;
    auto root=Join(fixtureRoot,L"tabs"),first=root?Join(root,L"First"):nullptr,second=root?Join(root,L"Second"):nullptr,hidden=root?Join(root,L"hidden.txt"):nullptr;
    ok=ok && root && first && second && hidden && CreateDirectoryW(root,nullptr) && CreateDirectoryW(first,nullptr) && CreateDirectoryW(second,nullptr);
    HANDLE file=ok?CreateFileW(hidden,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_HIDDEN,nullptr):INVALID_HANDLE_VALUE;
    ok=ok && file!=INVALID_HANDLE_VALUE;if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    auto nested=first?Join(first,L"Child"):nullptr,leaf=first?Join(first,L"nested.txt"):nullptr,only=second?Join(second,L"OnlyFolder"):nullptr;
    ok=ok && nested && leaf && only && CreateDirectoryW(nested,nullptr) && CreateDirectoryW(only,nullptr);
    HANDLE sample=ok?CreateFileW(leaf,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;
    ok=ok && sample!=INVALID_HANDLE_VALUE;if(sample!=INVALID_HANDLE_VALUE)CloseHandle(sample);
    auto inner=nested?Join(nested,L"leaf.txt"):nullptr;sample=ok?CreateFileW(inner,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;
    ok=ok && sample!=INVALID_HANDLE_VALUE;if(sample!=INVALID_HANDLE_VALUE)CloseHandle(sample);
    HWND host=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,1200,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(ok && host){
        for(Pane& p:app.panes){
            p.list=CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD|LVS_REPORT,0,0,600,300,host,nullptr,nullptr,nullptr);
            p.tabs=CreateWindowW(WC_TABCONTROLW,L"",WS_CHILD,0,0,600,28,host,nullptr,nullptr,nullptr);
            p.pathEdit=CreateWindowW(L"EDIT",L"",WS_CHILD,0,0,600,24,host,nullptr,nullptr,nullptr);
            p.filter=CreateWindowW(L"EDIT",L"",WS_CHILD,0,0,600,24,host,nullptr,nullptr,nullptr);
            p.tabCount=1;
        }
        ok=Navigate(0,root,true,true) && app.panes[0].count==3 && ListView_GetGroupCount(app.panes[0].list)==2 && Navigate(1,second,true,true);
        // Repeat transitions between mixed, file-only, folder-only and empty lists.
        auto visibleRows=[&](Pane& pane,unsigned expected){
            if(pane.count!=expected || static_cast<unsigned>(ListView_GetItemCount(pane.list))!=expected)return false;
            for(int r=0;r<static_cast<int>(expected);++r){LVITEMW item={};item.mask=LVIF_GROUPID;item.iItem=r;auto e=GetEntry(pane,r);RECT box={};
                if(!e || !ListView_GetItem(pane.list,&item) || item.iGroupId!=((e->attributes&FILE_ATTRIBUTE_DIRECTORY)?1:2) || !ListView_GetItemRect(pane.list,r,&box,LVIR_BOUNDS) || box.bottom<=box.top)return false;}
            return true;
        };
        const wchar_t* paths[]={first,nested,second,only,root,first};unsigned counts[]={2,1,1,0,3,2};
        for(unsigned pass=0;ok && pass<3;++pass)for(unsigned pane=0;ok && pane<2;++pane)for(unsigned step=0;ok && step<6;++step){ok=Navigate(pane,paths[step],true,false) && visibleRows(app.panes[pane],counts[step]);}
        if(ok){Navigate(0,root,true,false);Navigate(1,second,true,false);}
        Pane& p=app.panes[0];
        for(int row=0;ok && row<ListView_GetItemCount(p.list);++row){LVITEMW grouped={};grouped.mask=LVIF_GROUPID;grouped.iItem=row;auto entry=GetEntry(p,row);RECT bounds={};ok=entry && ListView_GetItem(p.list,&grouped) && grouped.iGroupId==((entry->attributes&FILE_ATTRIBUTE_DIRECTORY)?1:2) && ListView_GetItemRect(p.list,row,&bounds,LVIR_BOUNDS) && bounds.bottom>bounds.top;}
        if(ok){
            auto top=GetEntry(p,0);ok=top && (top->attributes&FILE_ATTRIBUTE_DIRECTORY) && Equal(top->name,L"First");
            Navigate(0,first,true,true);NewTab(0);Navigate(0,second,true,true);
            ok=ok && p.tabCount==2 && p.selectedTab==1 && p.folders[0].history.count==2 && p.folders[1].history.count==2;
            SwitchTab(0,0);ok=ok && Equal(p.path,first);History(0,-1);ok=ok && Equal(p.path,root);History(0,1);ok=ok && Equal(p.path,first);
            SwitchTab(0,1);ok=ok && Equal(p.path,second);History(0,-1);ok=ok && Equal(p.path,first);History(0,1);
            CopyText(p.folders[0].filter,128,L"hidden");p.folders[0].inspection=4;p.folders[1].inspection=1;p.sortColumn=3;p.descending=true;
            ResetTabFilters(p);ok=ok && !p.folders[0].filter[0] && !p.folders[0].inspection && !p.folders[1].inspection && !p.sortColumn && !p.descending;
            SwitchTab(0,0);CloseTab(0);ok=ok && p.tabCount==1 && p.selectedTab==0 && Equal(p.path,second) && Equal(p.folders[0].history.Current(),second);
            CloseTab(0);ok=ok && p.tabCount==1;
            NewTab(0);Navigate(0,first,true,true);NewTab(0);Navigate(0,root,true,true);
            CloseTabAt(0,0);ok=ok && p.tabCount==2 && p.selectedTab==1 && Equal(p.path,root);
            CloseTabAt(0,1);ok=ok && p.tabCount==1 && p.selectedTab==0 && Equal(p.path,first);
            SetActivePane(1);Navigate(1,root,true,true);History(1,-1);ok=ok && Equal(app.panes[1].path,second);History(1,1);ok=ok && Equal(app.panes[1].path,root);
            // This PC rows use absolute drive paths, not normal file selections.
            SetActivePane(0);ResetEntries(p);p.computer=true;CopyText(p.path,PATH_LIMIT,ComputerLocation);p.folders[0].history.Clear();p.folders[0].history.Push(ComputerLocation);
            auto entry=static_cast<FileEntry*>(Allocate(sizeof(FileEntry)));
            if(entry){CopyText(entry->name,260,root);entry->attributes=FILE_ATTRIBUTE_DIRECTORY;LVITEMW row={};row.mask=LVIF_TEXT|LVIF_PARAM;row.pszText=entry->name;row.lParam=reinterpret_cast<LPARAM>(entry);ListView_InsertItem(p.list,&row);p.count=1;ListView_SetItemState(p.list,0,LVIS_SELECTED,LVIS_SELECTED);OpenSelectedTab();ok=ok && p.tabCount==2 && Equal(p.path,root) && p.count==3 && !p.folders[p.selectedTab].history.Target(-1);}
            else ok=false;
        }
        // A slow old request cannot replace a newer folder, including after cancellation.
        if(!ok)ReportSelfTestDetail(L"DETAIL: tab fixture failed before background-listing checks.\r\n");
        app.dpi=96;app.window=host;p.summary=CreateWindowW(L"STATIC",L"",WS_CHILD,0,0,600,24,host,nullptr,nullptr,nullptr);
        auto stale=std::make_shared<DirectoryListing>();stale->path=first;HANDLE gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::thread delayed([stale,gate]{WaitForSingleObject(gate,INFINITE);CollectDirectory(*stale);});listingRuns[0]=stale;
        ok=ok&&Navigate(0,second,true,false);auto observedRun=listingRuns[0];DWORD waitStart=GetTickCount();while(listingRuns[0]&&GetTickCount()-waitStart<10000){PollDirectoryListings();Sleep(2);}
        if(observedRun && observedRun->done.load() && observedRun->error){wchar_t detail[100];wsprintfW(detail,L"DETAIL: async collector error=%u\r\n",observedRun->error);ReportSelfTestDetail(detail);}
        if(listingRuns[0]||!Equal(p.path,second)||p.count!=1){wchar_t detail[1100];wsprintfW(detail,L"DETAIL: async listing pending=%u rows=%u path=%s expected=%s\r\n",listingRuns[0]?1:0,p.count,p.path,second);ReportSelfTestDetail(detail);}
        ok=ok&&!listingRuns[0]&&Equal(p.path,second)&&p.count==1;SetEvent(gate);delayed.join();CloseHandle(gate);PollDirectoryListings();ok=ok&&Equal(p.path,second)&&p.count==1;
        // Failed asynchronous navigation must not expose the previous tab's rows.
        auto waitListing=[&](){DWORD start=GetTickCount();while(listingRuns[0]&&GetTickCount()-start<10000){PollDirectoryListings();Sleep(2);}return !listingRuns[0];};
        auto missing=Join(root,L"DeletedFolder");
        p.folders[0].history.Clear();p.folders[0].history.Push(second);p.selectedTab=0;p.tabCount=2;
        p.folders[1].history.Clear();p.folders[1].history.Push(missing);
        SwitchTab(0,1);bool failedTab=waitListing()&&p.selectedTab==1&&Equal(p.path,missing)&&p.unavailable&&p.count==0;
        if(!failedTab)ReportSelfTestDetail(L"DETAIL: failed async tab switch retained another tab's actionable files.\r\n");
        SwitchTab(0,0);bool restoredTab=waitListing()&&Equal(p.path,second)&&!p.unavailable&&p.count==1;
        auto& history=p.folders[0].history;history.Clear();history.Push(missing);history.Push(second);
        History(0,-1);if(listingRuns[0])listingRuns[0]->quiet=true;
        bool pendingHistory=history.position==1;
        bool failedHistory=waitListing()&&history.position==1&&Equal(p.path,second)&&!p.unavailable&&p.count==1;
        if(!pendingHistory||!failedHistory)ReportSelfTestDetail(L"DETAIL: failed async history changed its position before a successful folder load.\r\n");
        history.Clear();history.Push(first);history.Push(second);History(0,-1);
        bool successfulHistory=waitListing()&&history.position==0&&Equal(p.path,first)&&p.count==2;
        ok=ok&&missing&&failedTab&&restoredTab&&pendingHistory&&failedHistory&&successfulHistory;Release(missing);
        // Commands issued while a folder is loading retain its requested tab,
        // not the previously displayed path. No real storage is removed.
        history.Clear();history.Push(first);p.folders[1].history.Clear();p.folders[1].history.Push(second);p.selectedTab=0;p.tabCount=2;
        Navigate(0,first,true,false);waitListing();SwitchTab(0,1);Filter(0);waitListing();
        bool filteredTab=Equal(p.path,second)&&Equal(p.folders[p.selectedTab].history.Current(),second);
        if(!filteredTab)ReportSelfTestDetail(L"DETAIL: filter during async tab selection loaded the old folder.\r\n");
        p.selectedTab=0;Navigate(0,first,true,false);waitListing();SwitchTab(0,1);
        DEV_BROADCAST_VOLUME unrelated={};unrelated.dbcv_size=sizeof(unrelated);unrelated.dbcv_devicetype=DBT_DEVTYP_VOLUME;unrelated.dbcv_unitmask=PathDriveMask(L"Z:\\");DeviceChange(DBT_DEVICEREMOVECOMPLETE,reinterpret_cast<LPARAM>(&unrelated));waitListing();
        bool unrelatedRemoval=Equal(p.path,second)&&Equal(p.folders[p.selectedTab].history.Current(),second);
        if(!unrelatedRemoval)ReportSelfTestDetail(L"DETAIL: unrelated removal canceled a selected folder's pending listing.\r\n");
        p.selectedTab=0;Navigate(0,first,true,false);waitListing();NewTab(0);Navigate(0,second);RefreshAll();waitListing();
        bool toolNavigation=Equal(p.path,second);
        if(!toolNavigation)ReportSelfTestDetail(L"DETAIL: tool Open folder navigation was replaced by the trailing refresh.\r\n");
        ShowComputer(0,true,false);Navigate(0,second,true,true);DeviceChange(DBT_DEVICEREMOVECOMPLETE,reinterpret_cast<LPARAM>(&unrelated));waitListing();
        bool fromComputer=Equal(p.path,second)&&!p.computer;
        if(!fromComputer)ReportSelfTestDetail(L"DETAIL: unrelated removal replaced pending navigation from This PC.\r\n");
        Navigate(0,first,true,false);waitListing();CopyText(p.path,PATH_LIMIT,L"Z:\\DisconnectedFixture");p.storageMask=PathDriveMask(p.path);p.unavailable=false;p.computer=false;
        auto missingTarget=Join(root,L"Missing-After-Disconnect");Navigate(0,missingTarget,true,true);DeviceChange(DBT_DEVICEREMOVECOMPLETE,reinterpret_cast<LPARAM>(&unrelated));waitListing();
        bool failedFallback=p.unavailable&&p.count==0;
        if(!failedFallback)ReportSelfTestDetail(L"DETAIL: failed navigation restored actionable rows from disconnected storage.\r\n");Release(missingTarget);
        Navigate(0,second,true,false);waitListing();
        ShowWindow(host,SW_SHOWNOACTIVATE);ShowWindow(p.list,SW_SHOWNA);RECT dropBounds{};GetWindowRect(p.list,&dropBounds);POINT point={dropBounds.left+5,dropBounds.top+5};auto dropTarget=DropFolder(point);
        app.current=CreateWindowW(L"STATIC",L"Previous status",WS_CHILD,0,0,0,0,host,nullptr,nullptr,nullptr);
        ShowDropFeedback(dropTarget);
        wchar_t status[1400]={};GetWindowTextW(app.current,status,1400);
        bool hint=Equal(dropTarget,second)&&wcsstr(status,second)!=nullptr;
        ShowDropFeedback(nullptr);GetWindowTextW(app.current,status,1400);
        hint=hint&&Equal(status,L"Previous status");Release(dropTarget);
        if(!hint)ReportSelfTestDetail(L"DETAIL: drop did not use the pane address or restore its status after leaving.\r\n");
        auto pendingDrop=std::make_shared<DirectoryListing>();pendingDrop->path=first;listingRuns[0]=pendingDrop;
        dropTarget=DropFolder(point);bool blockedDrop=dropTarget==nullptr;Release(dropTarget);CancelListing(0);ShowWindow(host,SW_HIDE);
        if(!blockedDrop)ReportSelfTestDetail(L"DETAIL: drop into a loading folder used the previous destination.\r\n");
        ok=ok&&filteredTab&&unrelatedRemoval&&toolNavigation&&hint&&blockedDrop&&fromComputer&&failedFallback;
        DirectoryListing partial;partial.path=root;partial.limit=1;partial.queryCapacity=false;CollectDirectory(partial);if(partial.state!=ListingState::RowLimit)ReportSelfTestDetail(L"DETAIL: limited collector did not report a row limit.\r\n");ok=ok&&partial.state==ListingState::RowLimit&&ApplyListing(0,partial);
        for(auto state:{ListingState::RowLimit,ListingState::AllocationFailure,ListingState::EnumerationError}){p.listingState=state;p.sizesRunning=true;UpdatePaneSummary(p);wchar_t summary[512];GetWindowTextW(p.summary,summary,512);ok=ok&&wcsstr(summary,L"incomplete listing; total unknown")&&!wcsstr(summary,L"in folder");}
        Navigate(0,first,true,false);CancelListing(0);ok=ok&&!listingRuns[0];CancelTreeListings();app.window=nullptr;
        auto archive=Join(first,L"extensionless");
        HANDLE archiveFile=archive ? CreateFileW(archive,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr) : INVALID_HANDLE_VALUE;
        if (archiveFile!=INVALID_HANDLE_VALUE) CloseHandle(archiveFile);
        bool defaultTarget=false;
        if (archiveFile!=INVALID_HANDLE_VALUE && Navigate(0,first,true,false)) {
            for (int row=0;row<ListView_GetItemCount(p.list);++row) {
                auto entry=GetEntry(p,row); if (entry && Equal(entry->name,L"extensionless")) ListView_SetItemState(p.list,row,LVIS_SELECTED,LVIS_SELECTED);
            }
            app.active=0; app.window=host;
            archiveDialogFixture=[&](archive_ui::Request& request) {
                defaultTarget=request.extract && request.sources.size()==1 && Equal(request.sources[0].c_str(),archive) &&
                    Equal(Leaf(request.target.c_str()),L"extensionless - extracted");
                return archive_engine::Result{};
            };
            RunArchive(true);
            archiveDialogFixture={}; app.window=nullptr;
        }
        if (!defaultTarget) ReportSelfTestDetail(L"DETAIL: extensionless archives must propose a separate extraction folder.\r\n");
        ok=ok && defaultTarget;
        Release(archive);

        DirectoryListing sizes; sizes.path=first; sizes.queryCapacity=false; CollectDirectory(sizes);
        const bool sizeService=StartSizeService(host);
        if (sizeService) {
            app.autoSizes=app.sizeService=true;
            // The displayed path cannot be reopened. The listing worker's snapshot still identifies the folder.
            sizes.path=std::wstring(first)+L"\\stale-address";
            auto sized=[&]() {
                MSG msg={}; bool finished=false,found=false; const DWORD start=GetTickCount();
                while (!finished && GetTickCount()-start<10000) {
                    if (!PeekMessageW(&msg,host,WM_SIZE_BATCH,WM_SIZE_BATCH,PM_REMOVE)) { Sleep(2); continue; }
                    auto batch=reinterpret_cast<SizeBatch*>(msg.lParam);
                    if (batch->generation==p.sizeGeneration) {
                        for (unsigned i=0;i<batch->count;++i)
                            if (Equal(batch->results[i].name,L"Child") && batch->results[i].state==FolderSizeState::Complete) found=true;
                        finished=batch->finished;
                    }
                    Release(batch);
                }
                return found && finished;
            };
            const bool snapshotUsed=!sizes.canonical.empty() && ApplyListing(0,sizes) && sized();
            CopyText(p.path,PATH_LIMIT,first);
            BeginSizeScan(0);
            const bool fallbackUsed=sized();
            if (!snapshotUsed || !fallbackUsed) ReportSelfTestDetail(L"DETAIL: folder sizes must use the listing snapshot or resolve the pane path on the worker.\r\n");
            ok=ok && snapshotUsed && fallbackUsed;
            StopSizeService(); while (!SizeServiceStopped()) Sleep(2);
            MSG pending={}; while (PeekMessageW(&pending,host,WM_SIZE_BATCH,WM_SIZE_BATCH,PM_REMOVE)) Release(reinterpret_cast<void*>(pending.lParam));
            app.autoSizes=app.sizeService=false;
        } else ok=false;
        for(Pane& pane:app.panes){ResetEntries(pane);for(auto& tab:pane.folders)tab.history.Clear();}
    }else ok=false;
    if(host)DestroyWindow(host);
    Release(nested);Release(leaf);Release(only);Release(inner);
    Release(root);Release(first);Release(second);Release(hidden);memcpy(&app,saved,sizeof(App));Release(saved);return ok;
}
// Synthetic volume broadcasts exercise the real UI handlers without touching drives.
bool TestNativeStorageEvents() {
    auto saved=static_cast<App*>(Allocate(sizeof(App)));
    if (!saved) return false;
    memcpy(saved,&app,sizeof(App)); app={};
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_TREEVIEW_CLASSES|ICC_LISTVIEW_CLASSES|ICC_TAB_CLASSES};
    bool ok=InitCommonControlsEx(&common)!=FALSE;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc={}; wc.lpfnWndProc=TreeTestProc; wc.hInstance=instance; wc.lpszClassName=L"WaymarkStorageTest";
    ok=ok && (RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
    HWND host=ok ? CreateWindowW(wc.lpszClassName,L"",0,0,0,400,300,nullptr,nullptr,instance,nullptr) : nullptr;
    Job job={}; job.pauseEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    app.driveMask=PathDriveMask(L"Y:\\")|PathDriveMask(L"Z:\\");
    app.executableDriveMask=PathDriveMask(L"Z:\\");
    if (host && job.pauseEvent) {
        for (unsigned i=0;i<2;++i) {
            Pane& p=app.panes[i];
            p.tree=CreateWindowW(WC_TREEVIEWW,L"",WS_CHILD,0,0,100,100,host,nullptr,instance,nullptr);
            p.list=CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD|LVS_REPORT,0,0,100,100,host,nullptr,instance,nullptr);
            p.tabs=CreateWindowW(WC_TABCONTROLW,L"",WS_CHILD,0,0,100,100,host,nullptr,instance,nullptr);
            p.pathEdit=CreateWindowW(L"EDIT",L"",WS_CHILD,0,0,100,20,host,nullptr,instance,nullptr);
            CopyText(p.path,PATH_LIMIT,i ? L"Y:\\Keep" : L"Z:\\Removed");
            p.storageMask=PathDriveMask(p.path); p.tabCount=1; p.folders[0].history.Push(p.path);
            TreeNode(p,TVI_ROOT,L"Y:",L"Y:\\"); TreeNode(p,TVI_ROOT,L"Z:",L"Z:\\");
            auto entry=static_cast<FileEntry*>(Allocate(sizeof(FileEntry)));
            if (entry) {
                CopyText(entry->name,260,L"fixture");
                LVITEMW item={}; item.mask=LVIF_TEXT|LVIF_PARAM; item.pszText=entry->name; item.lParam=reinterpret_cast<LPARAM>(entry);
                if (ListView_InsertItem(p.list,&item)>=0) p.count=p.total=1;
                else Release(entry);
            }
            ok=ok && p.tree && p.list && p.tabs && p.pathEdit && p.count==1 && p.treeNodes==2;
        }
        Pane& p=app.panes[0]; Pane& other=app.panes[1];
        LONG generation=p.sizeGeneration;
        HTREEITEM keep=FindTreePath(other,TreeView_GetRoot(other.tree),L"Y:\\");
        job.storageMask=PathDriveMask(L"Z:\\"); app.job=&job;
        DEV_BROADCAST_VOLUME notice={}; notice.dbcv_size=sizeof(notice); notice.dbcv_devicetype=DBT_DEVTYP_VOLUME; notice.dbcv_unitmask=job.storageMask;
        DeviceChange(DBT_DEVICEREMOVECOMPLETE,reinterpret_cast<LPARAM>(&notice));
        ok=ok && p.unavailable && !p.count && ListView_GetItemCount(p.list)==0 && p.sizeGeneration!=generation && !p.largestSize;
        ok=ok && Equal(p.path,L"Z:\\Removed") && Equal(p.folders[0].history.Current(),p.path);
        ok=ok && !other.unavailable && other.count==1 && FindTreePath(other,TreeView_GetRoot(other.tree),L"Y:\\")==keep;
        ok=ok && !FindTreePath(p,TreeView_GetRoot(p.tree),L"Z:\\") && job.canceled && job.storageDisconnected && WaitForSingleObject(job.pauseEvent,0)==WAIT_OBJECT_0;
        ok=ok && app.executableStorageLost && !SaveCurrentWorkspace() && GetLastError()==ERROR_DEVICE_NOT_CONNECTED;
        DeviceChange(DBT_DEVICEARRIVAL,reinterpret_cast<LPARAM>(&notice));
        ok=ok && !(app.removedMask&notice.dbcv_unitmask) && p.unavailable && job.canceled; // No automatic resume.
        InterlockedExchange(&job.canceled,0); job.storageDisconnected=false; job.storageMask=PathDriveMask(L"Y:\\"); ResetEvent(job.pauseEvent);
        DeviceChange(DBT_DEVICEREMOVECOMPLETE,reinterpret_cast<LPARAM>(&notice));
        ok=ok && !job.canceled && !job.storageDisconnected && WaitForSingleObject(job.pauseEvent,0)==WAIT_TIMEOUT;
        app.job=nullptr;
        ok=ok && Navigate(0,ComputerLocation,true,true) && p.computer && !p.unavailable && !p.storageMask && !p.sizesRunning;
        ok=ok && Equal(p.path,ComputerLocation) && Equal(p.folders[0].history.Target(-1),L"Z:\\Removed");
        unsigned expected=0; DWORD mask=GetLogicalDrives()&~app.removedMask;
        for (unsigned i=0;i<26;++i) if (mask&(1u<<i)) ++expected;
        ok=ok && p.count==expected && p.total==expected;
        for (unsigned row=0;row<p.count;++row) { auto entry=GetEntry(p,static_cast<int>(row)); ok=ok && entry && (PathDriveMask(entry->name)&mask); }
        ListView_SetItemState(p.list,-1,LVIS_SELECTED,LVIS_SELECTED);
        auto paths=SelectedPaths(0); ok=ok && !paths.count; FreeShellPaths(paths);
        for (Pane& pane:app.panes) {
            pane.syncingTree=true; TreeView_DeleteAllItems(pane.tree); ResetEntries(pane);
            pane.folders[0].history.Clear();
        }
    } else ok=false;
    if (host) DestroyWindow(host);
    if (job.pauseEvent) CloseHandle(job.pauseEvent);
    memcpy(&app,saved,sizeof(App)); Release(saved); return ok;
}
bool TestNativeTransferReview() {
    unsigned savedDpi=app.dpi; HINSTANCE savedInstance=app.instance;
    app.dpi=96; app.instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc={}; wc.lpfnWndProc=TransferReviewProc; wc.hInstance=app.instance; wc.lpszClassName=L"WaymarkReviewTest";
    bool ok=RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
    for (int choice=0;ok && choice<6;++choice) for (unsigned moving=0;ok && moving<2;++moving) for (unsigned verify=0;ok && verify<2;++verify) {
        Job job={}; job.id=123; job.askOnConflict=true; job.moving=moving!=0;
        job.filter=categoryPatterns[choice];
        const wchar_t* expectedFilter=job.filter;
        if (!moving) {
            job.sourceLabel=const_cast<wchar_t*>(L"fixture source"); job.destinationLabel=const_cast<wchar_t*>(L"fixture target");
            RememberCompletedJob(&job);
            auto repeated=RepeatCompletedJob(job.id);
            ok=repeated && repeated->filter==expectedFilter;
            if (repeated) job.filter=repeated->filter;
            FreeJob(repeated); FreeCompletedJobs();
        }
        TransferReviewState state={}; state.job=&job; state.text=L"Disposable control fixture; no file operations.";
        HWND h=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,720,540,nullptr,nullptr,app.instance,&state);
        if (!h) { ok=false; break; }
        SendMessageW(state.policy,CB_SETCURSEL,static_cast<WPARAM>(choice),0);
        SendMessageW(state.verify,BM_SETCHECK,verify ? BST_CHECKED : BST_UNCHECKED,0);
        ok=ok && SendMessageW(state.category,CB_GETCURSEL,0,0)==choice;
        SendMessageW(h,WM_COMMAND,IDOK,0);
        ok=ok && state.done && state.accepted && job.askOnConflict==(choice==0) && job.replace==(choice==1) &&
            job.conflictChoice==policyChoices[choice] && job.verify==(moving || verify) && job.filter==categoryPatterns[choice];
    }
    if (ok) {
        Job job={}; TransferReviewState state={}; state.job=&job; state.text=L"Cancellation fixture.";
        HWND h=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,720,540,nullptr,nullptr,app.instance,&state);
        if (h) { job.canceled=1; SendMessageW(h,WM_TIMER,1,0); ok=state.done && !state.accepted && !IsWindow(h); }
        else ok=false;
    }
    app.dpi=savedDpi; app.instance=savedInstance; return ok;
}
bool TestSavedWorkspaceLayout(const wchar_t* fixtureRoot) {
    auto saved=static_cast<App*>(Allocate(sizeof(App))); if (!saved) return false;
    memcpy(saved,&app,sizeof(App)); app={};
    for (auto& pane:app.panes) CopyText(pane.path,PATH_LIMIT,fixtureRoot);
    RestoreWorkspace([](SavedSession& state) {
        state.view=static_cast<unsigned>(WorkspaceView::Single);
        state.splitView=static_cast<unsigned>(WorkspaceView::Columns);
        return SessionLoad::Loaded;
    });
    bool ok=app.views.current==WorkspaceView::Single;
    app.views.ToggleSplit();
    ok=ok && app.views.current==WorkspaceView::Columns;
    for (auto& pane:app.panes) for (auto& tab:pane.folders) tab.history.Clear();
    memcpy(&app,saved,sizeof(App)); Release(saved);
    return ok;
}
static bool openProfileBackup=false;
int RunApplication(ToolAction* startup) {
    EnableProductionArchives();
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    app.instance=GetModuleHandleW(nullptr); HDC dc=GetDC(nullptr); app.dpi=static_cast<unsigned>(GetDeviceCaps(dc,LOGPIXELSX)); ReleaseDC(nullptr,dc);
    if (!app.dpi) app.dpi=96;
    app.views.current=WorkspaceView::Stacked; app.views.split=WorkspaceView::Stacked;
    app.showTrees=true; app.autoSizes=true; app.logSizes=true; app.split=500; app.treeWidths[0]=app.treeWidths[1]=200;
    ReadColors(); app.background=CreateSolidBrush(CANVAS); app.white=CreateSolidBrush(SURFACE); app.tint=CreateSolidBrush(TINT); app.stripe=CreateSolidBrush(STRIPE); MakeFonts();
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES|ICC_TREEVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_TAB_CLASSES};
    if (!InitCommonControlsEx(&common)) return 1;
    WNDCLASSEXW wc={}; wc.cbSize=sizeof(wc); wc.hInstance=app.instance; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(app.instance,MAKEINTRESOURCEW(1)); wc.hIconSm=wc.hIcon; wc.lpfnWndProc=WindowProc; wc.lpszClassName=L"WaymarkFilesMain";
    if (!RegisterClassExW(&wc)) return 1;
    wc.lpszClassName=L"WaymarkNameDialog"; wc.lpfnWndProc=InputProc; wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1); RegisterClassExW(&wc);
    wc.lpszClassName=L"WaymarkConflictDialog"; wc.lpfnWndProc=ConflictProc; RegisterClassExW(&wc);
    wc.lpszClassName=L"WaymarkTransferDetails"; wc.lpfnWndProc=DetailsProc; RegisterClassExW(&wc);
    wc.lpszClassName=L"WaymarkTransferReview"; wc.lpfnWndProc=TransferReviewProc; RegisterClassExW(&wc);
    int windowWidth=Scale(1240),windowHeight=Scale(820);
    RECT work={};
    if (SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)) {
        int availableWidth=work.right-work.left-Scale(24),availableHeight=work.bottom-work.top-Scale(24);
        if (windowWidth>availableWidth) windowWidth=availableWidth;
        if (windowHeight>availableHeight) windowHeight=availableHeight;
    }
    HWND h=CreateWindowExW(0,L"WaymarkFilesMain",L"Waymark - WayFile",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,windowWidth,windowHeight,nullptr,nullptr,app.instance,nullptr); // no menu bar: MakeMenu runs in CreateControls
    if (!h) return 1;
    ShowWindow(h,SW_SHOW); UpdateWindow(h); SetFocus(app.panes[0].list);
    if(updater::environment(L"WAYMARK_EDITION")==L"Files")updater::homeReady({});
    if (openProfileBackup) PostMessageW(h,WM_COMMAND,ID_PROFILES,0); // started as Home's "Back up customer data"
    if (startup) {
        SetActivePane(0); Layout();
        if (startup->navigate) Navigate(0,startup->navigate);
        else if (startup->files.count) {
            auto parent=Duplicate(startup->files.paths[0]);
            if (parent) { *const_cast<wchar_t*>(Leaf(parent))=0; Navigate(0,parent,true); Release(parent); }
            if (startup->destination) Navigate(1,startup->destination,true);
            ImportFiles(startup->files,startup->destination);
        }
        FreeToolAction(*startup);
    }
    MSG message={};
    while (GetMessageW(&message,nullptr,0,0)>0) {
        if(RouteSystemOverviewMessage(message))continue;
        bool handled=false;
        if ((message.message==WM_KEYDOWN || message.message==WM_SYSKEYDOWN) && IsWindowEnabled(app.window) && !app.closing && MainOwnsMessage(message.hwnd,GetFocus())) {
            HWND focus=GetFocus(); bool list=false;
            for (unsigned i=0;i<2;++i) if (focus==app.panes[i].list) { SetActivePane(i); list=true; }
            bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0,alt=(GetKeyState(VK_MENU)&0x8000)!=0;
            if (ctrl && (GetKeyState(VK_SHIFT)&0x8000) && message.wParam=='S') { SendMessageW(h,WM_COMMAND,ID_SPLIT_VIEW,0); handled=true; }
            else if (list && ctrl && message.wParam=='C') { CopySelectionToClipboard(); handled=true; }
            else if (list && ctrl && message.wParam=='X') { CopySelectionToClipboard(true); handled=true; }
            else if (list && message.wParam==VK_DELETE) { DeleteSelection((GetKeyState(VK_SHIFT)&0x8000)!=0); handled=true; }
            else if (ctrl && (GetKeyState(VK_SHIFT)&0x8000) && message.wParam=='F') { RunTool(ToolMode::Search); handled=true; }
            else if (list && ctrl && message.wParam=='V') { PasteFiles(); handled=true; }
            else if (list && alt && message.wParam==VK_RETURN) { Properties(); handled=true; }
            else if (alt && message.wParam==VK_LEFT) { History(app.active,-1); handled=true; }
            else if (alt && message.wParam==VK_RIGHT) { History(app.active,1); handled=true; }
            else if (alt && message.wParam==VK_HOME) { Navigate(app.active,ComputerLocation); handled=true; }
            else if (ctrl && message.wParam==VK_RETURN) { OpenSelectedTab(); handled=true; }
            else if (ctrl && message.wParam=='T') { if(GetKeyState(VK_SHIFT)&0x8000)DuplicateTab(app.active);else NewTab(app.active); handled=true; }
            else if (ctrl && message.wParam=='W') { CloseTab(app.active); handled=true; }
            else if (ctrl && message.wParam=='L') { SetFocus(app.panes[app.active].pathEdit); SendMessageW(app.panes[app.active].pathEdit,EM_SETSEL,0,-1); handled=true; }
            else if (ctrl && message.wParam=='F') { SetFocus(app.panes[app.active].filter); SendMessageW(app.panes[app.active].filter,EM_SETSEL,0,-1); handled=true; }
            else if (ctrl && message.wParam=='R') { RefreshAll(); handled=true; }
            else if (ctrl && message.wParam=='D') { AddFavorite(); handled=true; }
            else if (ctrl && message.wParam==VK_TAB) {
                Pane& p=app.panes[app.active]; bool previous=(GetKeyState(VK_SHIFT)&0x8000)!=0;
                unsigned next=previous ? (p.selectedTab+p.tabCount-1)%p.tabCount : (p.selectedTab+1)%p.tabCount;
                SwitchTab(app.active,next); handled=true;
            } else if (message.wParam==VK_RETURN) {
                if (focus==app.panes[0].pathEdit) { Go(0); handled=true; }
                else if (focus==app.panes[1].pathEdit) { Go(1); handled=true; }
                else if (focus==app.panes[0].filter) { Filter(0); handled=true; }
                else if (focus==app.panes[1].filter) { Filter(1); handled=true; }
                else if (list) { EnterSelection(app.active); handled=true; }
            } else if (list && message.wParam==VK_BACK) { Up(app.active); handled=true; }
            else if (list && message.wParam=='A' && ctrl) { ListView_SetItemState(focus,-1,LVIS_SELECTED,LVIS_SELECTED); handled=true; }
            else if (message.wParam==VK_F6) {
                SetActivePane(1-app.active); Layout(); SetFocus(app.panes[app.active].list); handled=true;
            }
            else if (message.wParam==VK_F5) { StartCopy(app.active); handled=true; }
            else if (message.wParam==VK_F2) { Rename(); handled=true; }
            else if (message.wParam==VK_F7) { NewFolder(); handled=true; }
            else if (message.wParam==VK_F1) { ShowHelp(); handled=true; }
        }
        if (!handled && !IsDialogMessageW(h,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    if (app.icons) ImageList_Destroy(app.icons);
    FreeGlyphFonts(); DeleteObject(app.font); DeleteObject(app.bold); DeleteObject(app.titleFont); DeleteObject(app.small);
    DeleteObject(app.background); DeleteObject(app.white); DeleteObject(app.tint); DeleteObject(app.stripe); return 0;
}
static void WriteGlyphSheet(const wchar_t* file) { // capture aid: every command glyph at 96 and 120 DPI, as a 24-bit BMP
    const int cell=56,cols=16,dpis[2]={96,120}; std::vector<UINT> ids; bool seen[static_cast<int>(ToolbarIcon::Count)]={};
    for(UINT id=1;id<6000;++id){auto g=ButtonIcon(id);if(g!=ToolbarIcon::Count&&!seen[static_cast<int>(g)]){seen[static_cast<int>(g)]=true;ids.push_back(id);}}
    ids.push_back(ID_CLEAR_FILTER); ids.push_back(ID_COPY_PATH);
    const int rows=static_cast<int>((ids.size()+cols-1)/cols),width=cols*cell,height=2*rows*cell;
    HDC screen=GetDC(nullptr),dc=CreateCompatibleDC(screen); BITMAPINFO bi={}; bi.bmiHeader={sizeof(bi.bmiHeader),width,-height,1,24,BI_RGB};
    void* bits=nullptr; HBITMAP bmp=CreateDIBSection(screen,&bi,DIB_RGB_COLORS,&bits,nullptr,0); ReleaseDC(nullptr,screen);
    if(!bmp){DeleteDC(dc);return;}
    SelectObject(dc,bmp); RECT all={0,0,width,height}; FillRect(dc,&all,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    for(int d=0;d<2;++d){ app.dpi=dpis[d]; FreeGlyphFonts();
        for(size_t i=0;i<ids.size();++i){ int x=static_cast<int>(i%cols)*cell+8,y=(d*rows+static_cast<int>(i/cols))*cell+8; CommandGlyph(dc,ids[i],x,y,RGB(0x20,0x20,0x20),false,20); CommandGlyph(dc,ids[i],x+Scale(20)+4,y+Scale(2),RGB(0x00,0x5A,0x9E),false,16); } }
    BITMAPFILEHEADER fh={0x4D42,0,0,0,sizeof(fh)+sizeof(BITMAPINFOHEADER)}; bi.bmiHeader.biHeight=-height; const DWORD stride=((width*3+3)&~3u),bytes=stride*height; fh.bfSize=fh.bfOffBits+bytes;
    HANDLE f=CreateFileW(file,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr); DWORD n=0;
    if(f!=INVALID_HANDLE_VALUE){WriteFile(f,&fh,sizeof(fh),&n,nullptr);WriteFile(f,&bi.bmiHeader,sizeof(BITMAPINFOHEADER),&n,nullptr);WriteFile(f,bits,bytes,&n,nullptr);CloseHandle(f);}
    FreeGlyphFonts(); DeleteObject(bmp); DeleteDC(dc);
}
// Started from Home's "System overview": only the overview window, and WayFile ends when it closes.
static int RunSystemOverview() {
#ifdef WAYMARK_SYSTEM_OVERVIEW
    app.instance=GetModuleHandleW(nullptr);
    ShowSystemOverview(app.instance,nullptr);
    MSG message;
    while (SystemOverviewOpen() && GetMessageW(&message,nullptr,0,0)>0)
        if (!RouteSystemOverviewMessage(message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    return 0;
#else
    MessageBoxW(nullptr,L"Computer and storage overview is not included in this build.",L"WayFile",MB_OK|MB_ICONINFORMATION);
    return 1;
#endif
}
extern "C" void WINAPI WaymarkEntry() {
    if(const wchar_t* sheet=wcsstr(GetCommandLineW(),L"--glyph-sheet ")) { // development capture hook: --glyph-sheet <file.bmp>
        std::wstring file=sheet+14; if(!file.empty()&&file[0]==L'"'){file.erase(0,1);} while(!file.empty()&&(file.back()==L'"'||file.back()==L' '))file.pop_back();
        app.instance=GetModuleHandleW(nullptr); WriteGlyphSheet(file.c_str()); ExitProcess(0);
    }
    EntryMode mode=ParseEntryMode(GetCommandLineW());
    int result=0;
    if (mode==EntryMode::SelfTest) result=RunSelfTests();
    else if (mode==EntryMode::SystemOverview) result=RunSystemOverview();
    else { openProfileBackup=mode==EntryMode::ProfileBackup; result=RunApplication(); }
    ExitProcess(static_cast<UINT>(result));
}

#ifdef _MSC_VER
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) { WaymarkEntry(); return 0; }
#endif


