// Real tool commands and controls; no copy worker, elevation or host theme changes.
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <cstdio>
#include <filesystem>
static bool contrast=false;
static RECT fakeWork={};
static BOOL WINAPI TestParameters(UINT action,UINT size,PVOID value,UINT flags) {
    if(action==SPI_GETHIGHCONTRAST){auto hc=static_cast<HIGHCONTRASTW*>(value);hc->dwFlags=contrast?HCF_HIGHCONTRASTON:0;return TRUE;}
    if(action==SPI_GETWORKAREA&&fakeWork.right){*static_cast<RECT*>(value)=fakeWork;return TRUE;}
    return SystemParametersInfoW(action,size,value,flags);
}
static HWND trackedList=nullptr;
static unsigned listInvalidations=0;
static BOOL WINAPI TestInvalidate(HWND h,const RECT* rect,BOOL erase){if(h==trackedList)++listInvalidations;return InvalidateRect(h,rect,erase);}
static HMODULE dwmModule=nullptr;
static unsigned dwmLoads=0,dwmFrees=0;
static COLORREF captionColor=0,textColor=0;
static bool missingDwmProc=false;
static HMODULE WINAPI TestLoad(LPCWSTR name,HANDLE file,DWORD flags){auto module=LoadLibraryExW(name,file,flags);if(wcscmp(name,L"dwmapi.dll")==0&&module){dwmModule=module;++dwmLoads;}return module;}
static BOOL WINAPI TestFree(HMODULE module){if(module==dwmModule)++dwmFrees;return FreeLibrary(module);}
static HRESULT WINAPI TestDwm(HWND,DWORD attribute,LPCVOID data,DWORD){if(attribute==35)captionColor=*static_cast<const COLORREF*>(data);if(attribute==36)textColor=*static_cast<const COLORREF*>(data);return S_OK;}
static FARPROC WINAPI TestProc(HMODULE module,LPCSTR name){if(reinterpret_cast<ULONG_PTR>(name)>0xffff&&strcmp(name,"DwmSetWindowAttribute")==0)return missingDwmProc?nullptr:reinterpret_cast<FARPROC>(TestDwm);return GetProcAddress(module,name);}
static unsigned insertFailures=0;
static LRESULT WINAPI TestSend(HWND h,UINT m,WPARAM w,LPARAM l){if(m==LVM_INSERTITEMW&&insertFailures){--insertFailures;return -1;}return SendMessageW(h,m,w,l);}
static std::wstring testProfile,testDocuments;
static HRESULT WINAPI TestKnownFolder(REFKNOWNFOLDERID folder,DWORD flags,HANDLE token,PWSTR* path){
    if(testProfile.empty())return SHGetKnownFolderPath(folder,flags,token,path);
    const std::wstring* selected=nullptr;
    if(IsEqualGUID(folder,FOLDERID_Profile))selected=&testProfile;
    if(IsEqualGUID(folder,FOLDERID_Documents))selected=&testDocuments;
    if(!selected||selected->empty()){*path=nullptr;return E_FAIL;}
    *path=static_cast<PWSTR>(CoTaskMemAlloc((selected->size()+1)*sizeof(wchar_t)));
    if(!*path)return E_OUTOFMEMORY;
    memcpy(*path,selected->c_str(),(selected->size()+1)*sizeof(wchar_t));
    return S_OK;
}
#define SHGetKnownFolderPath TestKnownFolder
#define SendMessageW TestSend
#define LoadLibraryExW TestLoad
#define FreeLibrary TestFree
#define GetProcAddress TestProc
#define InvalidateRect TestInvalidate
#define SystemParametersInfoW TestParameters
#include "../src/tools.cpp"
#undef SHGetKnownFolderPath
#undef SendMessageW
#undef SystemParametersInfoW
#undef InvalidateRect
#undef LoadLibraryExW
#undef FreeLibrary
#undef GetProcAddress
namespace fs=std::filesystem;
static int failures=0;
static void Check(bool ok,const char* name){std::printf("%s: %s\n",ok?"PASS":"FAIL",name);failures+=!ok;}
static HWND CreateTool(ToolState& s,ToolMode mode){
    s.mode=mode;s.dpi=96;InitializeCriticalSection(&s.lock);ToolFont(&s);
    WNDCLASSW c={};c.lpfnWndProc=ToolProc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"Waymark.ToolsRegression";RegisterClassW(&c);
    HWND h=CreateWindowW(c.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,920,600,nullptr,nullptr,c.hInstance,&s);KillTimer(h,1);return h;
}
static void FreeTool(ToolState& s){
    if(IsWindow(s.window))DestroyWindow(s.window);
    while(s.first){auto r=s.first;s.first=r->next;Release(r->name);Release(r->detail);Release(r->path);Release(r->other);Release(r);}
    FreeToolAction(s.action);Release(s.scanRoot);Release(s.otherRoot);DeleteObject(s.font);DeleteObject(s.boldFont);DeleteObject(s.headingFont);DeleteCriticalSection(&s.lock);
}
int main(){
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);
    const auto base=fs::temp_directory_path()/(L"WaymarkToolsUI-"+std::to_wstring(GetCurrentProcessId()));
    const auto left=base/L"left",right=base/L"right";fs::create_directories(left);fs::create_directories(right);
    for(auto dir:{left,right}){FILE* f=nullptr;_wfopen_s(&f,(dir/L"fixture.txt").c_str(),L"wb");if(!f)return 2;std::fputs("untouched",f);std::fclose(f);}
    {
        auto baseline=base/L"left.sha256";
        FILE* manifest=nullptr;
        _wfopen_s(&manifest,baseline.c_str(),L"wb");
        if(!manifest)return 2;
        std::fputs("original baseline\n",manifest);
        std::fclose(manifest);
        ToolState s={};
        HWND h=CreateTool(s,ToolMode::Checksums);
        SetWindowTextW(s.root,left.c_str());
        static bool prompted=false;
        UiDialogHook=[](const TASKDIALOGCONFIG& dialog){
            prompted=dialog.nDefaultButton==IDNO&&wcsstr(dialog.pszContent,L"left.sha256")!=nullptr;
            return IDNO;
        };
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(100,BN_CLICKED),0);
        Check(prompted&&!s.thread&&fs::file_size(baseline)==18,"No keeps the original checksum baseline and skips the worker");
        UiDialogHook=[](const TASKDIALOGCONFIG&){return IDYES;};
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(100,BN_CLICKED),0);
        const bool completed=s.thread&&WaitForSingleObject(s.thread,5000)==WAIT_OBJECT_0;
        Check(completed&&fs::file_size(baseline)>18&&!checksum_list::verify(left.wstring()).listFailed,
              "Yes creates a valid replacement checksum manifest");
        if(s.thread){WaitForSingleObject(s.thread,INFINITE);CloseHandle(s.thread);}
        UiDialogHook=nullptr;
        FreeTool(s);
    }
    {
        const auto profile=base/L"Account",oldDocuments=profile/L"Documents",redirected=base/L"Cloud"/L"Documents";
        fs::create_directories(oldDocuments);
        fs::create_directories(redirected);
        testProfile=profile.wstring();
        testDocuments=redirected.wstring();
        ToolState s={};
        HWND h=CreateTool(s,ToolMode::Profiles);
        AddRow(&s,L"Account",L"Profile candidate",profile.c_str());
        RenderRows(&s);
        ListView_SetItemState(s.list,0,LVIS_SELECTED,LVIS_SELECTED);
        for(unsigned i=0;i<7;++i)SendMessageW(s.checks[i],BM_SETCHECK,i==1?BST_CHECKED:BST_UNCHECKED,0);
        SetWindowTextW(s.target,right.c_str());
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(103,BN_CLICKED),0);
        Check(s.finished&&s.action.files.count==1&&Equal(s.action.files.paths[0],redirected.c_str()),
              "Profile Backup uses resolved Documents even when an old local folder still exists");
        FreeTool(s);
        testProfile.clear();testDocuments.clear();
    }
    for(bool toLeft:{false,true}){
        ToolState s={};s.scanRoot=Duplicate(left.c_str());HWND h=CreateTool(s,ToolMode::Compare);s.otherRoot=Duplicate(right.c_str());
        AddRow(&s,L"fixture.txt",L"Newer",(left/L"fixture.txt").c_str(),(right/L"fixture.txt").c_str(),static_cast<unsigned>(toLeft?folder_compare::Kind::NewerRight:folder_compare::Kind::NewerLeft));
        SendMessageW(h,WM_COMMAND,toLeft?104:103,0);
        Check(s.finished && s.action.updateNewer && s.action.files.count==1 && Equal(s.action.destination,(toLeft?left:right).c_str()) && Equal(s.action.files.paths[0],((toLeft?right:left)/L"fixture.txt").c_str()),toLeft?"Copy to left records right-to-left transfer without row selection":"Copy to right records left-to-right transfer without row selection");
        Check(fs::file_size(left/L"fixture.txt")==9 && fs::file_size(right/L"fixture.txt")==9,"command planning leaves fixture files untouched");FreeTool(s);
    }
    {
        ToolState s={};HWND h=CreateTool(s,ToolMode::History);AddRow(&s,L"Job",L"Finished",left.c_str(),right.c_str(),1);RenderRows(&s);ListView_SetItemState(s.list,0,LVIS_SELECTED,LVIS_SELECTED);
        SendMessageW(h,WM_COMMAND,104,0);Check(s.finished && Equal(s.action.navigate,right.c_str()) && !s.action.files.count,"History extra action still navigates to destination");FreeTool(s);
    }
    {
        ToolState s={};HWND h=CreateTool(s,ToolMode::Search);trackedList=s.list;listInvalidations=0;RenderRows(&s);Check(listInvalidations==0,"empty idle list requests no redraw");
        AddRow(&s,L"fixture",L"",left.c_str());RenderRows(&s);Check(ListView_GetItemCount(s.list)==1 && listInvalidations>0,"new results render and invalidate");listInvalidations=0;
        for(int i=0;i<10;++i)RenderRows(&s);Check(listInvalidations==0,"finished list requests no redraw over ten idle ticks");
        contrast=true;SendMessageW(h,WM_SETTINGCHANGE,0,0);
        Check(s.plain && (GetWindowLongW(s.root,GWL_EXSTYLE)&WS_EX_CLIENTEDGE) && (GetWindowLongW(s.start,GWL_STYLE)&BS_TYPEMASK)==BS_PUSHBUTTON,"active dialog switches to native controls in high contrast");
        Check(captionColor==0xffffffffu && textColor==0xffffffffu,"high contrast restores native caption and text colors");
        contrast=false;SendMessageW(h,WM_THEMECHANGED,0,0);
        Check(!s.plain && !(GetWindowLongW(s.root,GWL_EXSTYLE)&WS_EX_CLIENTEDGE) && (GetWindowLongW(s.start,GWL_STYLE)&BS_TYPEMASK)==BS_OWNERDRAW,"active dialog restores house controls after high contrast");
        UiColors colors;Check(captionColor==ColorRef(colors.canvas)&&textColor==ColorRef(colors.ink),"house caption colors return after high contrast");
        missingDwmProc=true;CanvasFrame(h);Check(dwmLoads>0&&dwmLoads==dwmFrees,"caption refresh releases DWM library including missing-procedure fallback");missingDwmProc=false;
        Check(ListView_GetItemCount(s.list)==1,"theme refresh retains results");FreeTool(s);
    }
    {
        ToolState s={};HWND h=CreateTool(s,ToolMode::Search);AddRow(&s,L"a",L"",left.c_str());AddRow(&s,L"b",L"",left.c_str());
        insertFailures=2;SendMessageW(h,WM_TIMER,1,0);wchar_t status[420]{};GetWindowTextW(s.status,status,420);
        Check(s.renderPending&&ListView_GetItemCount(s.list)==0&&wcsstr(status,L"incomplete"),"persistent row insertion failure retains results and reports incomplete rendering");
        SendMessageW(h,WM_TIMER,1,0);Check(s.renderPending&&ListView_GetItemCount(s.list)==0,"failed insertion stays eligible for retry");
        s.thread=CreateEventW(nullptr,TRUE,TRUE,nullptr);s.started=false;SendMessageW(h,WM_TIMER,1,0);GetWindowTextW(s.status,status,420);
        Check(!s.renderPending&&ListView_GetItemCount(s.list)==2&&wcsstr(status,L"Finished"),"healthy timer retries both rows and restores finished feedback");CloseHandle(s.thread);s.thread=nullptr;FreeTool(s);
    }
    {
        ToolState s={};HWND h=CreateTool(s,ToolMode::History);AddRow(&s,L"Job",L"Finished",left.c_str(),right.c_str(),1);
        insertFailures=1;SendMessageW(h,WM_TIMER,1,0);wchar_t status[420]{};GetWindowTextW(s.status,status,420);
        Check(!s.thread&&s.renderPending&&wcsstr(status,L"incomplete"),"History rows without a worker report incomplete rendering");
        SendMessageW(h,WM_TIMER,1,0);GetWindowTextW(s.status,status,420);
        Check(!s.renderPending&&ListView_GetItemCount(s.list)==1&&!wcsstr(status,L"incomplete"),"recovered History rows without a worker clear the incomplete feedback");FreeTool(s);
    }
    {
        // The result columns fill the list minus its own scroll bar. That bar follows the window's DPI; the old code multiplied the system-DPI width by the tool scale again.
        ToolState s={};HWND h=CreateTool(s,ToolMode::Compare);s.dpi=192;LayoutTool(&s);RECT inside={};GetClientRect(s.list,&inside);int sum=0;for(int i=0;i<4;++i)sum+=ListView_GetColumnWidth(s.list,i);
        const int expected=inside.right-UiScrollbarWidth(s.list)-2;Check(sum<=expected&&sum>=expected-3,"result columns leave exactly the list's own scroll bar width at a scaled tool DPI");FreeTool(s);(void)h;
    }
    for(int width:{920,512}){
        // 512 DIP is a 1024 px work area at 200%: Compare's 692 DIP action row cannot fit on one line.
        fakeWork={0,0,width+24,900};ToolState s={};HWND h=CreateTool(s,ToolMode::Compare);RECT outer={0,0,width,560};AdjustWindowRect(&outer,WS_OVERLAPPEDWINDOW,FALSE);
        SetWindowPos(h,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER);RECT client;GetClientRect(h,&client);
        auto at=[&](HWND c){RECT r;GetWindowRect(c,&r);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);return r;};
        bool inside=client.right==width,apart=true;HWND buttons[]={s.start,s.stop,s.open,s.copy,s.extra,s.close};
        for(auto b:buttons){RECT r=at(b);inside=inside&&r.left>=0&&r.top>=0&&r.right<=client.right&&r.bottom<=client.bottom;RECT x;for(HWND other:{s.list,s.status,s.start,s.stop,s.open,s.copy,s.extra,s.close})if(other!=b){RECT o=at(other);apart=apart&&!IntersectRect(&x,&r,&o);}}
        char name[120];std::snprintf(name,sizeof(name),"Compare actions at %d DIP stay inside the window without overlapping each other, the list or the status",width);Check(inside&&apart,name);
        FreeTool(s);fakeWork={};
    }
    fs::remove_all(base);return failures?1:0;
}

