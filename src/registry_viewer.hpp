// Registry inspection and reviewed edits run in one owned request worker.
#include <memory>
#include <atomic>
#include <thread>
#include <optional>
#include <commdlg.h>
#include "registry_edit_export.hpp"
#include "pe_keyboard.hpp"
#include "hive_chooser.hpp"
#include "registry_start.hpp"
#pragma comment(lib,"comdlg32.lib")
namespace viewer {
using registry_edit::Action;
static HWND win,hiveCombo,tree,values,pathText,editExport,editApply,editActions,openButton;static std::vector<std::wstring> files,labels,paths;
static HFONT body=nullptr;static UINT dpi=96;static std::wstring installLabel;static bool publishing=false,closeAfterRead=false,closeOwner=false,standalone=false;
struct KeyRow {std::wstring name,path;bool children=false;};
struct ValueRow {std::wstring name,type,value;bool defaultName;registry_edit::Value raw;};
struct Read {std::wstring file,label,path,discover,error;HTREEITEM parent=nullptr;bool children=false,values=false,fresh=false;std::vector<KeyRow> keys;std::vector<ValueRow> rows;std::vector<std::wstring> files,labels;std::optional<registry_edit::Change> edit;registry_edit::Applied editResult{ERROR_GEN_FAILURE};std::atomic<bool>done{false};};
static std::shared_ptr<Read> reading;static std::thread worker;
static std::wstring displayedFile,displayedKey;static std::vector<ValueRow> displayedValues;
// The opened hive's private copy, kept until the hive is chosen again; used only by the one request worker or after its join.
static std::unique_ptr<offline_windows::HiveCopy> hive;static std::wstring hiveFile;static HWND refocus;
static int d(int n){return MulDiv(n,int(dpi),96);}
static bool busy(){return bool(reading);}
static void editEnabled(){
 const int index=ListView_GetNextItem(values,-1,LVNI_SELECTED);
 const bool enabled=!reading&&ListView_GetSelectedCount(values)==1&&index>=0&&size_t(index)<displayedValues.size()&&registry_edit::editable(displayedValues[size_t(index)].raw);
 for(HWND button:{editExport,editApply})if(button)EnableWindow(button,enabled);
 if(editActions)EnableWindow(editActions,!reading&&!displayedFile.empty());
}
// Disabling the focused tree drops keyboard focus; it returns to that control unless the user went elsewhere.
static void readEnabled(bool yes){if(!yes){const HWND f=GetFocus();refocus=f==tree||f==values||f==hiveCombo||f==openButton?f:nullptr;}for(HWND c:{hiveCombo,tree,values,openButton})if(c)EnableWindow(c,yes);editEnabled();if(yes&&refocus&&!GetFocus()&&GetActiveWindow()==win)SetFocus(refocus);if(yes)refocus=nullptr;}
static bool hasSubkeys(HKEY parent,const std::wstring&path){HKEY k{};if(registry_edit::openKey(parent,path,KEY_READ,k)!=ERROR_SUCCESS)return false;DWORD n=0;RegQueryInfoKeyW(k,nullptr,nullptr,nullptr,&n,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);RegCloseKey(k);return n>0;}
static void collect(Read&r){
 if(r.edit){
  if(!r.edit->target.empty())r.editResult.error=registry_edit::exportChange(*r.edit);
  else if(!pe_keyboard::isPE())r.editResult.error=ERROR_NOT_SUPPORTED;
  else if(DWORD volume=0;registry_edit::identifyWindowsVolume(volume))r.editResult=registry_edit::applyChange(*r.edit,true,volume);
  else r.editResult.error=ERROR_ACCESS_DENIED;
  return;
 }
 if(!r.discover.empty()){WIN32_FIND_DATAW data{};HANDLE f=FindFirstFileW((r.discover+L"*").c_str(),&data);if(f!=INVALID_HANDLE_VALUE){do{const std::wstring name=data.cFileName;if(!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||name==L"."||name==L".."||(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;const auto file=r.discover+name+L"\\NTUSER.DAT";if(offline_windows::fileSize(file)){r.files.push_back(file);r.labels.push_back(L"User "+name);}}while(FindNextFileW(f,&data));FindClose(f);}}
 if(r.fresh||!hive||hiveFile!=r.file){hive.reset();hive=std::make_unique<offline_windows::HiveCopy>(r.file);hiveFile=r.file;}
 if(!hive->key){r.error=r.label+L" could not be read (Windows error "+std::to_wstring(hive->error)+L").";hive.reset();return;}
 HKEY key{};if(const auto error=registry_edit::openKey(hive->key,r.path,KEY_READ,key);error!=ERROR_SUCCESS){r.error=error==ERROR_REPARSE_TAG_INVALID?L"Registry links are not followed in an offline Windows.":L"This registry key could not be read.";return;}struct CloseKey {HKEY key;~CloseKey(){RegCloseKey(key);}} closeKey{key};
 if(r.children){wchar_t name[256];for(DWORD i=0;;++i){DWORD n=256;LONG result=RegEnumKeyExW(key,i,name,&n,nullptr,nullptr,nullptr,nullptr);if(result!=ERROR_SUCCESS){if(result!=ERROR_NO_MORE_ITEMS)r.error=L"Some registry keys could not be read.";break;}const auto child=r.path.empty()?std::wstring(name):r.path+L"\\"+name;r.keys.push_back({name,child,hasSubkeys(key,name)});}}
 if(r.values){std::vector<BYTE> data(1<<16);wchar_t name[16384];for(DWORD i=0;;++i){DWORD n=16384,size=DWORD(data.size()),type=0;LONG result=RegEnumValueW(key,i,name,&n,nullptr,&type,data.data(),&size);if(result==ERROR_MORE_DATA){if(size>data.size()&&size<=1024*1024){data.resize(size);--i;}else r.error=L"One or more registry values exceeded the viewer's read limit.";continue;}if(result!=ERROR_SUCCESS){if(result!=ERROR_NO_MORE_ITEMS)r.error=L"Some registry values could not be read.";break;}
  ValueRow row{n?name:L"(Default)",offline_windows::typeName(type),offline_windows::valueText(type,data.data(),size),n==0,{}};
  if(standalone&&size<=registry_edit::maxValueBytes)row.raw={type,{data.begin(),data.begin()+size}};
  r.rows.push_back(std::move(row));}}
}
static void runRequest(const std::shared_ptr<Read>& request,const wchar_t* status){
 reading=request;readEnabled(false);SetWindowTextW(pathText,status);
 try{if(!SetTimer(win,1,30,nullptr))throw GetLastError();worker=std::thread([request]{try{collect(*request);}catch(...){request->error=L"Registry inspection could not finish. Open the section again to retry.";}request->done.store(true,std::memory_order_release);});}catch(...){KillTimer(win,1);reading.reset();readEnabled(true);SetWindowTextW(pathText,L"Registry inspection could not start. Open the section again to retry.");}}
static void start(HTREEITEM parent,const std::wstring&path,bool children,bool showValues,const std::wstring&discover=L"",bool fresh=false){if(reading)return;const auto i=size_t(SendMessageW(hiveCombo,CB_GETCURSEL,0,0));if(i>=files.size())return;auto request=std::make_shared<Read>();request->fresh=fresh;request->file=files[i];request->label=labels[i];request->path=path;request->parent=parent;request->children=children;request->values=showValues;request->discover=discover;runRequest(request,L"Reading registry (read-only)...");}
static void openHive(const std::wstring& discover=L"");
static void finish(){if(!reading||!reading->done.load(std::memory_order_acquire))return;worker.join();auto result=reading;reading.reset();KillTimer(win,1);if(closeAfterRead){const HWND owner=GetWindow(win,GW_OWNER);DestroyWindow(win);if(closeOwner&&owner)PostMessageW(owner,WM_CLOSE,0,0);closeOwner=false;return;}publishing=true;
 if(result->edit){
  const auto& outcome=result->editResult;
  if(result->edit->target.empty()){
   const bool applied=outcome.error==ERROR_SUCCESS;
   auto detail=applied?std::wstring{}:L"Windows error "+std::to_wstring(outcome.error)+L".";
   if(outcome.restored)detail+=L" The original registry file was restored.";
   if(!outcome.backup.empty())detail+=(outcome.logsOnly?L"\n\nOriginal log files remain beside this backup name\n":L"\n\nOriginal registry file backup and matching logs, when present\n")+outcome.backup;
   if(outcome.error==ERROR_ALREADY_EXISTS)detail+=L" An existing file blocked the edit.";
   if(outcome.error==ERROR_REGISTRY_CORRUPT)detail+=L" This Windows was not shut down cleanly. Save an edited copy instead.";
   if(outcome.error==ERROR_BUSY)detail+=L" Another Waymark registry edit is in progress. Try again after it finishes.";
   if(outcome.error==ERROR_ACCESS_DENIED)detail+=L" Choose an offline Windows on a disk that can be written, not the Windows running now.";
   ListView_DeleteAllItems(values);displayedValues.clear();
   if(outcome.error==ERROR_REVISION_MISMATCH)detail+=L" The key or value no longer matches the reviewed operation.";
   ui::notify(win,L"Waymark - Offline Registry Viewer",applied?L"Registry change saved.":L"Could not confirm the registry update.",detail.c_str(),applied?TD_INFORMATION_ICON:TD_ERROR_ICON);
   publishing=false;openHive();return;
  }
  const auto status=outcome.error==ERROR_SUCCESS?L"Edited copy saved and checked. The Windows itself stayed unchanged.":
   outcome.error==ERROR_REVISION_MISMATCH?L"The key or value no longer matches the reviewed operation.":
   L"Export failed (Windows error "+std::to_wstring(outcome.error)+L"). The Windows itself stayed unchanged.";
  SetWindowTextW(pathText,status.c_str());publishing=false;readEnabled(true);return;
 }
 for(size_t i=0;i<result->files.size();++i){files.push_back(result->files[i]);labels.push_back(result->labels[i]);SendMessageW(hiveCombo,CB_ADDSTRING,0,LPARAM(labels.back().c_str()));}
 if(result->children){SendMessageW(tree,WM_SETREDRAW,FALSE,0); // the hive returns subkeys sorted: TVI_SORT would rescan the branch per key (CLSID: 12,000 keys, 11 s)
  for(auto&row:result->keys){paths.push_back(row.path);TVINSERTSTRUCTW item{};item.hParent=result->parent;item.hInsertAfter=TVI_LAST;item.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_CHILDREN;item.item.pszText=row.name.data();item.item.lParam=LPARAM(paths.size()-1);item.item.cChildren=row.children?1:0;SendMessageW(tree,TVM_INSERTITEMW,0,LPARAM(&item));}TreeView_Expand(tree,result->parent,TVE_EXPAND);SendMessageW(tree,WM_SETREDRAW,TRUE,0);InvalidateRect(tree,nullptr,TRUE);}
 if(result->values){displayedFile=result->error.empty()?result->file:L"";displayedKey=result->path;displayedValues.clear();ListView_DeleteAllItems(values);for(auto&row:result->rows){LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=ListView_GetItemCount(values);item.pszText=row.name.data();int at=ListView_InsertItem(values,&item);if(at<0){result->error=L"Some registry values could not be displayed. Select the key again to retry.";break;}ListView_SetItemText(values,at,1,row.type.data());ListView_SetItemText(values,at,2,row.value.data());displayedValues.push_back(std::move(row));}}
 auto status=result->error;
 if(status.empty()){
  status=standalone?installLabel:installLabel+L"  |  "+result->label;
  if(!result->path.empty())status+=(standalone?L"  |  ":L"\\")+result->path;
 }
 SetWindowTextW(pathText,status.c_str());publishing=false;readEnabled(true);}
struct EditDialog {registry_edit::Change& change;std::wstring initial;DWORD type;HWND name=nullptr,value=nullptr,hint=nullptr;};
static bool multilineValue(DWORD type){return type==REG_BINARY||type==REG_MULTI_SZ;}
static INT_PTR CALLBACK editProc(HWND dialog,UINT message,WPARAM value,LPARAM data){
 auto state=reinterpret_cast<EditDialog*>(GetWindowLongPtrW(dialog,DWLP_USER));
 if(message==WM_INITDIALOG){
  state=reinterpret_cast<EditDialog*>(data);SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
  const bool key=state->change.action==Action::CreateKey,newValue=state->change.action==Action::CreateValue;
  SetWindowTextW(dialog,key?L"Waymark - New registry key":newValue?L"Waymark - New registry value":L"Waymark - Edit registry value");
  RECT bounds{};GetClientRect(dialog,&bounds);const int width=MulDiv(bounds.right,96,int(ui::dpi));
  const bool multiline=multilineValue(state->type);
  auto field=[&](const wchar_t* label,const wchar_t* initial,int top,UINT limit,bool lines=false){
   ui::place(ui::text(dialog,label,0),16,top,width-32,24);
   const DWORD style=lines?ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|WS_VSCROLL:ES_AUTOHSCROLL;
   const auto control=CreateWindowExW(WS_EX_CLIENTEDGE,WC_EDITW,initial,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
    0,0,0,0,dialog,nullptr,GetModuleHandleW(nullptr),nullptr);
   SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);
   SendMessageW(control,EM_SETLIMITTEXT,limit,0);ui::place(control,16,top+26,width-32,lines?108:28);return control;
  };
  if(key||newValue)state->name=field(key?L"Key name":L"Value name (leave empty for Default)",L"",14,key?255:1024);
  if(!key)state->value=field(offline_windows::typeName(state->type),state->initial.c_str(),newValue?74:14,
   multiline?UINT(registry_edit::maxEditorChars):1024,multiline);
  if(((key||newValue)&&!state->name)||(!key&&!state->value)){EndDialog(dialog,IDCANCEL);return TRUE;}
  const wchar_t* help=state->type==REG_BINARY?L"Enter pairs of hexadecimal digits, such as 00 AF FF.":
   state->type==REG_MULTI_SZ?L"Enter one string per line. Leave the field empty for an empty list.":
   state->type==REG_DWORD||state->type==REG_QWORD?L"Enter a decimal or hexadecimal number, such as 0x10.":L"";
  state->hint=ui::text(dialog,help,0);
  const int footer=(newValue?136:76)+(multiline?80:0);
  ui::place(state->hint,16,footer,width-32,32);
  auto next=ui::button(dialog,L"Continue",IDOK,true),cancel=ui::button(dialog,L"Cancel",IDCANCEL);
  ui::place(next,16,footer+36,138,32);ui::place(cancel,164,footer+36,100,32);
  SendMessageW(dialog,DM_SETDEFID,IDOK,0);const auto first=state->name?state->name:state->value;
  SetFocus(first);SendMessageW(first,EM_SETSEL,0,-1);return FALSE;
 }
 if(message==WM_DRAWITEM&&ui::drawButton(data))return TRUE;
 if(message==WM_COMMAND&&LOWORD(value)==IDOK&&state){
  wchar_t input[registry_edit::maxEditorChars+1]{};
  if(state->name){GetWindowTextW(state->name,input,_countof(input));state->change.name=input;}
  if(state->value){
   GetWindowTextW(state->value,input,_countof(input));
   if(state->change.action==Action::EditValue&&state->initial==input)state->change.after=state->change.before;
   else if(!registry_edit::encode(state->type,input,state->change.after)){SetWindowTextW(state->hint,L"Check the format and length of the value.");return TRUE;}
  }
  if(registry_edit::validChange(state->change))EndDialog(dialog,IDOK);
  else SetWindowTextW(state->hint,L"Enter a single key name without a backslash.");
  return TRUE;
 }
 if(message==WM_CLOSE||(message==WM_COMMAND&&LOWORD(value)==IDCANCEL)){EndDialog(dialog,IDCANCEL);return TRUE;}
 return FALSE;
}
static const ValueRow* selectedValue(){
 const int index=ListView_GetNextItem(values,-1,LVNI_SELECTED);
 if(ListView_GetSelectedCount(values)!=1||index<0||size_t(index)>=displayedValues.size())return nullptr;
 const auto& row=displayedValues[size_t(index)];
 return registry_edit::editable(row.raw)?&row:nullptr;
}
static void editSelected(bool apply,Action action=Action::EditValue,DWORD type=REG_SZ){
 if(!standalone||reading||displayedFile.empty()||(apply&&!editApply))return;
 registry_edit::Change change{displayedFile,{},displayedKey,{},{},{},action};
 std::wstring initial;
 if(action==Action::EditValue||action==Action::DeleteValue){
  const auto row=selectedValue();if(!row)return;
  change.name=row->defaultName?L"":row->name;change.before=row->raw;type=row->raw.type;initial=registry_edit::inputText(row->raw);
 }else if(action==Action::DeleteKey){
  if(change.path.empty())return;
  const auto split=change.path.find_last_of(L'\\');
  change.name=change.path.substr(split==change.path.npos?0:split+1);
  change.path=split==change.path.npos?L"":change.path.substr(0,split);
 }
 if(action!=Action::DeleteKey&&action!=Action::DeleteValue){
  EditDialog input{change,initial,type};
  struct Template {DLGTEMPLATE dialog;WORD menu=0,type=0,title=0;};
  alignas(DWORD) Template form{};
  form.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;form.dialog.cx=260;form.dialog.cy=action==Action::CreateValue?150:110;
  if(multilineValue(type))form.dialog.cy+=55;
  if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,win,editProc,reinterpret_cast<LPARAM>(&input))!=IDOK)return;
 }
 if(!apply){
  wchar_t output[32768]=L"Edited registry.hive";
  OPENFILENAMEW save{sizeof(save)};save.hwndOwner=win;save.lpstrFile=output;save.nMaxFile=_countof(output);
  save.lpstrDefExt=L"hive";save.lpstrFilter=L"Registry copy (*.hive)\0*.hive\0All files\0*.*\0\0";
  save.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_NOREADONLYRETURN;
  if(!GetSaveFileNameW(&save))return;
  change.target=output;
 }
 constexpr const wchar_t* captions[]={L"Edit value",L"Create value",L"Delete value",L"Create key",L"Delete empty key"};
 auto detail=std::wstring(captions[size_t(action)])+L"\n"+(change.path.empty()?L"(root)":change.path)+L"\\ "+(change.name.empty()?L"(Default)":change.name);
 if(action!=Action::CreateKey&&action!=Action::DeleteKey)detail+=L"\nType: "+std::wstring(offline_windows::typeName(type));
 if(action==Action::EditValue||action==Action::DeleteValue)
  detail+=L"\nCurrent: "+offline_windows::valueText(type,change.before.bytes.data(),DWORD(change.before.bytes.size()));
 if(action==Action::EditValue||action==Action::CreateValue)
  detail+=L"\nNew: "+offline_windows::valueText(change.after.type,change.after.bytes.data(),DWORD(change.after.bytes.size()));
 detail+=apply?L"\n\nChange this offline Windows directly\n"+change.source+L"\nWaymark keeps the original registry file and its logs beside it as a backup.":
   L"\n\nSave to: "+change.target+L"\nThe Windows itself stays unchanged. The copy must be a new file.";
 if(ui::ask(win,L"Waymark - Offline Registry Viewer",L"Review the registry change",detail.c_str(),L"",{IDYES,apply?L"Change this Windows":L"Export verified copy"},L"Cancel")!=IDYES)return;
 auto request=std::make_shared<Read>();request->edit=std::move(change);
 runRequest(request,apply?L"Changing the offline Windows and checking it...":L"Saving and checking the edited copy...");
}
static void showActions(){
 if(reading||displayedFile.empty())return;
 const auto menu=CreatePopupMenu(),types=CreatePopupMenu();
 if(!menu||!types){if(menu)DestroyMenu(menu);if(types)DestroyMenu(types);return;}
 constexpr DWORD valueTypes[]={REG_SZ,REG_EXPAND_SZ,REG_DWORD,REG_QWORD,REG_BINARY,REG_MULTI_SZ};
 constexpr const wchar_t* typeLabels[]={L"Text",L"Expandable text",L"32-bit number (DWORD)",L"64-bit number (QWORD)",L"Binary (hexadecimal)",L"Multi-string"};
 for(UINT i=0;i<_countof(valueTypes);++i)AppendMenuW(types,MF_STRING,10+i,typeLabels[i]);
 if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(types),L"New value"))DestroyMenu(types);
 AppendMenuW(menu,MF_STRING,1,L"New key...");
 AppendMenuW(menu,MF_STRING|(selectedValue()?MF_ENABLED:MF_GRAYED),2,L"Delete selected value...");
 AppendMenuW(menu,MF_STRING|(displayedKey.empty()?MF_GRAYED:MF_ENABLED),3,L"Delete selected key if empty...");
 RECT button{};GetWindowRect(editActions,&button);
 const int picked=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,button.left,button.bottom,0,win,nullptr);
 DestroyMenu(menu);
 const bool apply=editApply!=nullptr;
 if(picked==1)editSelected(apply,Action::CreateKey);
 if(picked==2)editSelected(apply,Action::DeleteValue);
 if(picked==3)editSelected(apply,Action::DeleteKey);
 if(picked>=10&&picked<10+int(_countof(valueTypes)))editSelected(apply,Action::CreateValue,valueTypes[picked-10]);
}
static void openHive(const std::wstring&discover){if(reading)return;publishing=true;displayedFile.clear();displayedValues.clear();TreeView_DeleteAllItems(tree);ListView_DeleteAllItems(values);paths.clear();const auto i=size_t(SendMessageW(hiveCombo,CB_GETCURSEL,0,0));if(i>=files.size()){publishing=false;return;}TVINSERTSTRUCTW t{};t.hParent=TVI_ROOT;t.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_CHILDREN;t.item.pszText=labels[i].data();t.item.lParam=-1;t.item.cChildren=1;auto root=reinterpret_cast<HTREEITEM>(SendMessageW(tree,TVM_INSERTITEMW,0,LPARAM(&t)));TreeView_SelectItem(tree,root);publishing=false;start(root,L"",true,true,discover,true);}
static void layout();
// Another Windows in the standalone viewer: all its registry sections, like Windows Recovery opens them.
static void switchWindows(const std::wstring& windows){
 if(!standalone||reading||windows.empty())return;
 installLabel=windows;files.clear();labels.clear();for(auto name:{L"SOFTWARE",L"SYSTEM",L"SAM",L"SECURITY",L"DEFAULT"}){files.push_back(windows+L"\\System32\\config\\"+name);labels.push_back(std::wstring(L"HKLM\\")+name);}
 SendMessageW(hiveCombo,CB_RESETCONTENT,0,0);for(auto&l:labels)SendMessageW(hiveCombo,CB_ADDSTRING,0,LPARAM(l.c_str()));SendMessageW(hiveCombo,CB_SETCURSEL,0,0);ShowWindow(hiveCombo,SW_SHOWNA);layout();
 openHive();
}
static void switchFile(const std::wstring& path){
 if(!standalone||reading||path.empty())return;
 installLabel=path;
 files={path};labels={path.substr(path.find_last_of(L"\\/")+1)};
 SendMessageW(hiveCombo,CB_RESETCONTENT,0,0);
 SendMessageW(hiveCombo,CB_ADDSTRING,0,LPARAM(labels.front().c_str()));
 SendMessageW(hiveCombo,CB_SETCURSEL,0,0);
 openHive();
}
static std::wstring pathOf(LPARAM p){return p<0||size_t(p)>=paths.size()?L"":paths[size_t(p)];}
static void setFont(){for(HWND c:{hiveCombo,pathText,tree,values})SendMessageW(c,WM_SETFONT,WPARAM(body),TRUE);}
static void rebuildFont(){HFONT next=CreateFontW(-d(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,ui::variableFont()?L"Segoe UI Variable Text":L"Segoe UI");if(!next)return;HFONT old=body;body=next;setFont();if(old)DeleteObject(old);}
static void layout(){if(!win)return;RECT r{};GetClientRect(win,&r);const int w=MulDiv(r.right,96,int(dpi)),h=MulDiv(r.bottom,96,int(dpi)),bottom=h-(editExport?72:24);ui::clearCards(win);auto place=[](HWND c,int x,int y,int width,int height){SetWindowPos(c,nullptr,d(x),d(y),std::max(1,d(width)),std::max(1,d(height)),SWP_NOZORDER|SWP_NOACTIVATE);};const bool sections=IsWindowVisible(hiveCombo)!=FALSE;place(hiveCombo,24,20,openButton?220:320,240);if(openButton)place(openButton,sections?256:24,16,196,34);const int pathX=openButton?(sections?468:236):360;place(pathText,pathX,24,w-pathX-24,24);ui::cardList().push_back({win,RECT{d(24),d(64),d(w-24),d(bottom)}});const int split=std::max(240,(w-48)*2/5);place(tree,32,72,split-16,bottom-80);place(values,24+split,72,w-56-split,bottom-80);if(editExport)place(editExport,24,h-56,190,34);if(editApply)place(editApply,226,h-56,154,34);if(editActions)place(editActions,editApply?392:226,h-56,152,34);const int vw=d(w-64-split);ListView_SetColumnWidth(values,0,vw*30/100);ListView_SetColumnWidth(values,1,vw*18/100);ListView_SetColumnWidth(values,2,vw*52/100-ui::scrollbarWidth(values));ui::laidOut(win);}
static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;switch(m){
 case WM_SIZE:layout();return 0;case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DPICHANGED:{dpi=HIWORD(a);const auto r=reinterpret_cast<RECT*>(b);if(r)SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);rebuildFont();layout();return 0;} // the viewer owns its font; shared ui fonts belong to the owner
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:setFont();for(HWND c:{tree,values})SetWindowTheme(c,ui::highContrast?L"":L"Explorer",nullptr);SetWindowTheme(hiveCombo,ui::highContrast?L"":L"CFD",nullptr);layout();return 0;
 case WM_TIMER:if(a==1){finish();return 0;}break;
 case WM_DRAWITEM:if(ui::drawButton(b))return TRUE;break;
 case WM_COMMAND:if(!reading&&LOWORD(a)==1&&HIWORD(a)==CBN_SELCHANGE)openHive();if(HIWORD(a)==BN_CLICKED&&(LOWORD(a)==5||LOWORD(a)==6))editSelected(LOWORD(a)==6);if(LOWORD(a)==7&&HIWORD(a)==BN_CLICKED&&editActions)showActions();if(LOWORD(a)==8&&HIWORD(a)==BN_CLICKED&&openButton&&!reading){std::wstring path,windows;if(hive_chooser::choose(w,L"Choose the Windows to inspect",L"SOFTWARE",path,&windows)){if(windows.empty())switchFile(path);else switchWindows(windows);}}return 0;
 case WM_NOTIFY:{if(publishing||reading)break;auto n=reinterpret_cast<NMHDR*>(b);if(n->hwndFrom==values&&n->code==LVN_ITEMCHANGED)editEnabled();if(n->hwndFrom==tree&&n->code==TVN_ITEMEXPANDINGW){auto t=reinterpret_cast<NMTREEVIEWW*>(b);if(t->action==TVE_EXPAND&&!(t->itemNew.state&TVIS_EXPANDEDONCE)&&!TreeView_GetChild(tree,t->itemNew.hItem))start(t->itemNew.hItem,pathOf(t->itemNew.lParam),true,false);}
  if(n->hwndFrom==tree&&n->code==TVN_SELCHANGEDW){auto t=reinterpret_cast<NMTREEVIEWW*>(b);start(t->itemNew.hItem,pathOf(t->itemNew.lParam),false,true);}break;}
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={d(640),d(420)};return 0;
 case WM_CLOSE:if(reading){if(reading->edit&&reading->edit->target.empty())return 0;closeAfterRead=true;SetWindowTextW(pathText,L"Closing when the current registry request finishes...");return 0;}DestroyWindow(w);return 0;
 case WM_DESTROY:if(worker.joinable())worker.join();reading.reset();hive.reset();hiveFile.clear();displayedFile.clear();displayedValues.clear();refocus=nullptr;editExport=editApply=editActions=openButton=nullptr;KillTimer(w,1);ui::clearCards(w);if(body)DeleteObject(body);body=nullptr;win=nullptr;if(standalone){ui::cleanup();PostQuitMessage(0);}return 0;}return DefWindowProcW(w,m,a,b);}
static std::wstring shown; // the Windows folder the open viewer belongs to
// Opens the viewer for this Windows, replacing one open for another Windows. False while that one is still reading.
static bool openSelection(HWND owner,const std::wstring& identity,const std::wstring& title,std::vector<std::wstring> selections,
                          std::vector<std::wstring> names,const std::wstring& discover=L""){
 if(win){if(!_wcsicmp(shown.c_str(),identity.c_str())){SetForegroundWindow(win);return true;}if(busy()){SetForegroundWindow(win);return false;}DestroyWindow(win);}
 shown=identity;files=std::move(selections);labels=std::move(names);paths.clear();closeAfterRead=closeOwner=false;standalone=!owner;
 static bool registered=false;if(!registered){WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);c.lpszClassName=L"WaymarkRegistryViewer";RegisterClassW(&c);registered=true;}
 win=CreateWindowExW(0,L"WaymarkRegistryViewer",L"Waymark - Offline Registry Viewer",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,100,100,owner,nullptr,GetModuleHandleW(nullptr),nullptr);if(!win)return false;if(standalone){ui::init(win);ShowWindow(ui::brandControl,SW_HIDE);}installLabel=standalone?title:title+L" (read-only)";dpi=ui::windowDpi(win);ui::surface(win);ui::frame(win);SendMessageW(win,WM_SETICON,ICON_SMALL,LPARAM(ui::icon(130,16)));SendMessageW(win,WM_SETICON,ICON_BIG,LPARAM(ui::icon(130,32)));
 hiveCombo=CreateWindowW(L"COMBOBOX",L"Registry section",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,win,(HMENU)1,nullptr,nullptr);SetWindowTheme(hiveCombo,L"CFD",nullptr);for(auto&l:labels)SendMessageW(hiveCombo,CB_ADDSTRING,0,LPARAM(l.c_str()));SendMessageW(hiveCombo,CB_SETCURSEL,0,0);pathText=ui::text(win,L"",2,nullptr,SS_PATHELLIPSIS);ui::secondary(pathText);SetPropW(pathText,L"WaymarkCanvas",(HANDLE)1);
 tree=CreateWindowExW(0,WC_TREEVIEWW,L"Registry keys",WS_CHILD|WS_VISIBLE|WS_TABSTOP|TVS_HASBUTTONS|TVS_LINESATROOT|TVS_SHOWSELALWAYS,0,0,1,1,win,(HMENU)3,nullptr,nullptr);values=CreateWindowExW(0,WC_LISTVIEWW,L"Registry values",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS,0,0,1,1,win,(HMENU)4,nullptr,nullptr);ListView_SetExtendedListViewStyle(values,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
 if(standalone){if(files.size()<=1)ShowWindow(hiveCombo,SW_HIDE);openButton=ui::button(win,L"Open another Windows...",8);editExport=ui::button(win,L"Edit and export value...",5,true);EnableWindow(editExport,FALSE);if(pe_keyboard::isPE()){editApply=ui::button(win,L"Edit this Windows...",6);EnableWindow(editApply,FALSE);}editActions=ui::button(win,L"Registry actions",7);EnableWindow(editActions,FALSE);}
 {const wchar_t*columns[]={L"Name",L"Type",L"Data"};for(int c=0;c<3;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.pszText=const_cast<wchar_t*>(columns[c]);col.cx=120;ListView_InsertColumn(values,c,&col);}}for(HWND c:{tree,values})ui::modern(c);ui::polishList(values);rebuildFont();ui::initialSize(win,980,640,dpi);layout();ShowWindow(win,SW_SHOWNORMAL);openHive(discover);return true;}
static bool open(HWND owner,const std::wstring& windows,const std::wstring& title){
 std::vector<std::wstring> selections,names;const auto config=windows+L"\\System32\\config\\";
 for(auto name:{L"SOFTWARE",L"SYSTEM",L"SAM",L"SECURITY",L"DEFAULT"}){selections.push_back(config+name);names.push_back(std::wstring(L"HKLM\\")+name);}
 return openSelection(owner,windows,title,std::move(selections),std::move(names),windows.substr(0,windows.find_last_of(L'\\'))+L"\\Users\\");
}
static bool openFile(const std::wstring& path){
 return openSelection(nullptr,path,path,{path},{path.substr(path.find_last_of(L"\\/")+1)});
}
}
