// Inert Shell fakes and hidden controls only; no app or chooser is launched.
#include "../src/shell_integration.cpp"
#include "../src/app.cpp"
#include <filesystem>
#include <cstdio>
static int failures=0,questions=0,answer=IDYES;static bool changeSelection=false,failLaunch=false;
static std::vector<std::wstring> opened;
static unsigned chooserCalls=0;static OPENASINFO chooserInfo={};static std::wstring chooserPath;static HRESULT chooserResult=S_OK;
static HRESULT WINAPI FakeChooser(HWND,const OPENASINFO* info){++chooserCalls;chooserInfo=*info;chooserPath=info->pcszFile;return chooserResult;}
static void Check(bool ok,const char* name){std::printf("%s: %s\n",ok?"PASS":"FAIL",name);failures+=!ok;}
static BOOL WINAPI FakeExecute(SHELLEXECUTEINFOW* info){opened.push_back(info->lpFile);if(failLaunch){SetLastError(ERROR_NO_ASSOCIATION);return FALSE;}return TRUE;}
static int FakeDialog(const TASKDIALOGCONFIG& c){++questions;if(changeSelection){ListView_SetItemState(app.panes[0].list,-1,0,LVIS_SELECTED);changeSelection=false;}return c.dwCommonButtons&TDCBF_YES_BUTTON?answer:IDOK;}
static void Add(const wchar_t* name,DWORD attrs){Pane& p=app.panes[0];auto e=static_cast<FileEntry*>(Allocate(sizeof(FileEntry)));*e={};CopyText(e->name,260,name);e->attributes=attrs;LVITEMW row={};row.mask=LVIF_TEXT|LVIF_PARAM;row.iItem=ListView_GetItemCount(p.list);row.pszText=e->name;row.lParam=reinterpret_cast<LPARAM>(e);int n=ListView_InsertItem(p.list,&row);ListView_SetItemState(p.list,n,LVIS_SELECTED,LVIS_SELECTED);++p.count;}

static void CheckComputerColumns(){
    app.window=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,app.instance,nullptr);
    auto& pane=app.panes[0];
    pane.list=CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD|LVS_REPORT,0,0,0,0,app.window,nullptr,app.instance,nullptr);
    if(!app.window || !pane.list){Check(false,"hidden workspace and list created");if(app.window)DestroyWindow(app.window);app.window=nullptr;return;}
    for(int i=0;i<9;++i){LVCOLUMNW column={};column.mask=LVCF_WIDTH;column.cx=100;ListView_InsertColumn(pane.list,i,&column);}
    app.views.Select(WorkspaceView::Columns);app.showTrees=true;app.treeWidths[0]=130;
    for(auto& p:app.panes)p.tabCount=1;
    auto layout=[&](int clientWidth,int split){
        app.split=split;SetWindowPos(app.window,nullptr,0,0,Scale(clientWidth),Scale(650),SWP_NOZORDER|SWP_NOACTIVATE);Layout();
    };
    auto column=[&](int i){return ListView_GetColumnWidth(pane.list,i);};
    bool narrow=true,medium=true,wide=true,folder=true;
    for(unsigned dpi:{96u,144u,192u}){
        app.dpi=dpi;pane.computer=true;
        layout(884,0);
        narrow=narrow&&column(0)>=Scale(116)&&column(1)==Scale(72)&&column(2)==0;
        layout(940,500);
        medium=medium&&column(0)>=Scale(116)&&column(1)==Scale(72)&&column(2)>=Scale(90)&&column(2)<Scale(110);
        layout(2060,500);
        wide=wide&&column(0)>=Scale(116)&&column(1)==Scale(90)&&column(2)==Scale(160)&&column(3)==Scale(110)&&column(4)==Scale(110);
        pane.computer=false;layout(884,0);
        folder=folder&&column(0)==Scale(116)&&column(1)==Scale(72)&&column(2)==0;
    }
    Check(narrow,"narrow This PC pane preserves Name and Capacity before Usage at 100/150/200% scaling");
    Check(medium,"widening This PC restores a compact Usage column");
    Check(wide,"wide This PC pane restores full Usage, Available and Type");
    Check(folder,"folder view retains its narrow Name and Size columns");
    DestroyWindow(app.window);app.window=nullptr;pane.list=nullptr;app.dpi=96;
}

static void CollectIcons(HMENU menu,std::vector<UINT>& ids){for(int n=0;n<GetMenuItemCount(menu);++n){MENUITEMINFOW info={sizeof(info)};info.fMask=MIIM_DATA|MIIM_FTYPE|MIIM_SUBMENU;GetMenuItemInfoW(menu,n,TRUE,&info);if(!(info.fType&MFT_SEPARATOR))ids.push_back(static_cast<UINT>(info.dwItemData));if(info.hSubMenu)CollectIcons(info.hSubMenu,ids);}}
static void RasterChecks(){
 std::vector<UINT> ids;FileMenuState s={};s.selected=1;for(HMENU m:{BuildFileMenu(s),BuildSupportMenu(),BuildTabMenu(true,true),MakeMenu()}){CollectIcons(m,ids);DestroyMenu(m);}s.computer=true;HMENU m=BuildFileMenu(s);CollectIcons(m,ids);DestroyMenu(m);
 bool resources=true;for(int n=0;n<18;++n)resources=resources&&FindResourceW(app.instance,MAKEINTRESOURCEW(300+n),RT_GROUP_ICON)!=nullptr;Check(resources,"existing toolbar color resource ordinals remain present");
 BITMAPINFO info={};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=128;info.bmiHeader.biHeight=-128;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;void* bits=nullptr;HBITMAP bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);HDC dc=CreateCompatibleDC(nullptr);HGDIOBJ old=SelectObject(dc,bitmap);bool visible=true,monochrome=true,bounded=true,measured=true;
 for(unsigned dpi:{96u,120u,144u,192u}){app.dpi=dpi;MEASUREITEMSTRUCT measure={};measure.CtlType=ODT_MENU;WindowProc(nullptr,WM_MEASUREITEM,0,reinterpret_cast<LPARAM>(&measure));measured=measured&&measure.itemWidth==static_cast<UINT>(Scale(28))&&measure.itemHeight==static_cast<UINT>(Scale(20));
 for(unsigned style=0;style<3;++style){app.highContrast=style==2;COLORREF expected=GetSysColor(style==1?COLOR_GRAYTEXT:style==2?COLOR_HIGHLIGHTTEXT:COLOR_MENUTEXT);DWORD background=expected==RGB(255,255,255)?0:0xffffffu;DWORD ink=GetBValue(expected)<<16|GetGValue(expected)<<8|GetRValue(expected);
 for(UINT id:ids){if(!id)continue;for(int n=0;n<128*128;++n)static_cast<DWORD*>(bits)[n]=background;DRAWITEMSTRUCT item={};item.CtlType=ODT_MENU;item.hDC=dc;item.itemData=id;item.itemState=style==1?ODS_GRAYED:style==2?ODS_SELECTED:0;item.rcItem={16,16,16+Scale(28),16+Scale(20)};WindowProc(nullptr,WM_DRAWITEM,0,reinterpret_cast<LPARAM>(&item));GdiFlush();unsigned count=0;for(int y=0;y<128;++y)for(int x=0;x<128;++x){DWORD pixel=static_cast<DWORD*>(bits)[y*128+x]&0xffffffu;if(pixel!=background){++count;monochrome=monochrome&&pixel==ink;bounded=bounded&&x>=item.rcItem.left&&x<item.rcItem.right&&y>=item.rcItem.top&&y<item.rcItem.bottom;}}visible=visible&&count>4;}
 }}
 Check(visible&&bounded,"all real menu command glyphs render visibly inside their callback bounds at four DPI scales");Check(monochrome,"normal, disabled and high contrast menu glyphs use one consistent vector palette");Check(measured,"menu gutter and height scale consistently with glyphs");
 app.dpi=96;app.highContrast=false;SelectObject(dc,old);DeleteDC(dc);DeleteObject(bitmap);
 // Export the shared vector family for locked-desktop visual QA.
 const int width=640,height=240;info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);dc=CreateCompatibleDC(nullptr);old=SelectObject(dc,bitmap);for(int n=0;n<width*height;++n)static_cast<DWORD*>(bits)[n]=0xffffff;
 for(int n=0;n<static_cast<int>(ToolbarIcon::Count);++n){int x=(n%10)*64+16,y=(n/10)*60+8;DrawLineIcon(dc,static_cast<ToolbarIcon>(n),x,y,32,RGB(24,45,63),2);char label[12];sprintf_s(label,"%d",n);SetBkMode(dc,TRANSPARENT);TextOutA(dc,x,y+34,label,static_cast<int>(strlen(label)));}GdiFlush();
 wchar_t file[PATH_LIMIT]={};GetModuleFileNameW(nullptr,file,PATH_LIMIT);auto output=std::filesystem::path(file).parent_path()/L"menu-glyphs.bmp";HANDLE f=CreateFileW(output.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);BITMAPFILEHEADER head={};head.bfType=0x4d42;head.bfOffBits=sizeof(head)+sizeof(BITMAPINFOHEADER);head.bfSize=head.bfOffBits+width*height*4;DWORD written=0;bool saved=f!=INVALID_HANDLE_VALUE&&WriteFile(f,&head,sizeof(head),&written,nullptr)&&WriteFile(f,&info.bmiHeader,sizeof(info.bmiHeader),&written,nullptr)&&WriteFile(f,bits,width*height*4,&written,nullptr);if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);Check(saved,"offscreen shared glyph board saved");SelectObject(dc,old);DeleteDC(dc);DeleteObject(bitmap);
}
int main(){
 INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);app.instance=GetModuleHandleW(nullptr);app.dpi=96;shell.execute=FakeExecute;UiDialogHook=FakeDialog;
 Pane& p=app.panes[0];p.list=CreateWindowW(WC_LISTVIEWW,L"",WS_POPUP|LVS_REPORT,0,0,400,300,nullptr,nullptr,app.instance,nullptr);
 auto base=std::filesystem::temp_directory_path()/(L"WaymarkContext-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(base/L"folder");CopyText(p.path,PATH_LIMIT,base.c_str());
 for(const wchar_t* name:{L"one.txt",L"two.txt"}){HANDLE f=CreateFileW((base/name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(f==INVALID_HANDLE_VALUE)return 2;CloseHandle(f);Add(name,0);}
 EnterSelection(0);Check(opened.size()==2&&questions==1,"bulk file Open confirms then opens every captured file");opened.clear();questions=0;answer=IDNO;EnterSelection(0);Check(opened.empty()&&questions==1,"declined bulk Open launches nothing");
 answer=IDYES;changeSelection=true;opened.clear();EnterSelection(0);Check(opened.size()==2,"bulk Open uses captured paths when confirmation changes selection");ListView_SetItemState(p.list,-1,LVIS_SELECTED,LVIS_SELECTED);
 failLaunch=true;opened.clear();EnterSelection(0);Check(opened.size()==2,"one launch failure does not silently skip remaining selected files");failLaunch=false;
 answer=IDYES;Add(L"folder",FILE_ATTRIBUTE_DIRECTORY);opened.clear();EnterSelection(0);Check(opened.empty(),"mixed folder/file Open never partially launches files");
 ResetEntries(p);Add(L"one.txt",0);Add(L"missing.txt",0);opened.clear();EnterSelection(0);Check(opened.empty(),"all captured paths are checked before any launch");
 Check(TestFileMenus(),"existing menu invariants remain valid");
 
 FileMenuState ms={};ms.selected=1;HMENU menu=BuildFileMenu(ms);Check(!(GetMenuState(menu,ID_OPEN_WITH,MF_BYCOMMAND)&MF_GRAYED),"Open with is enabled for one file");DestroyMenu(menu);ms.folderSelected=true;menu=BuildFileMenu(ms);Check(GetMenuState(menu,ID_OPEN_WITH,MF_BYCOMMAND)==0xffffffffu,"Open with is absent on a folder");DestroyMenu(menu);ms.selected=2;ms.folderSelected=false;menu=BuildFileMenu(ms);Check(GetMenuState(menu,ID_OPEN_WITH,MF_BYCOMMAND)==0xffffffffu,"Open with is absent for multiple files");DestroyMenu(menu);
 Check(ButtonIcon(ID_SHELL_OPEN)==ToolbarIcon::Open&&ButtonIcon(ID_OPEN_WITH)==ToolbarIcon::OpenWith&&ButtonIcon(ID_EXPLORER)==ToolbarIcon::Folder&&ButtonIcon(ID_SAFE_REMOVE)==ToolbarIcon::Eject,"Open, chooser, Explorer and eject have semantic glyphs");
 menu=BuildSupportMenu();Check(MenuIconsComplete(menu),"support popup uses the shared menu icon contract");DestroyMenu(menu);
 shell.openWith=FakeChooser;Check(OpenShellWithFile(nullptr,(base/L"one.txt").c_str())==S_OK&&chooserCalls==1&&chooserPath==(base/L"one.txt").wstring()&&chooserInfo.pcszClass==nullptr&&chooserInfo.oaifInFlags==OAIF_EXEC,"native chooser receives one file and execution only, no registration flags");
 chooserResult=HRESULT_FROM_WIN32(ERROR_CANCELLED);Check(OpenShellWithFile(nullptr,L"C:\\fixture.txt")==chooserResult,"chooser cancellation retains its HRESULT");shell.openWith=nullptr;Check(OpenShellWithFile(nullptr,L"C:\\fixture.txt")==HRESULT_FROM_WIN32(ERROR_CALL_NOT_IMPLEMENTED),"missing Shell chooser reports unavailable");
 shell.openWith=FakeChooser;chooserCalls=0;ResetEntries(p);Add(L"one.txt",0);WindowProc(nullptr,WM_COMMAND,ID_OPEN_WITH,0);Check(chooserCalls==1,"Open with command routes selected file to chooser");Add(L"two.txt",0);WindowProc(nullptr,WM_COMMAND,ID_OPEN_WITH,0);Check(chooserCalls==1,"Open with dispatch rejects multiple selection");

 RasterChecks();ResetEntries(p);DestroyWindow(p.list);std::filesystem::remove_all(base);CheckComputerColumns();return failures?1:0;
}
