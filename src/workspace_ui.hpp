#pragma once
#include "workspace_catalog.hpp"
#include "native_ui.hpp"
#include "grouped_list.hpp"

namespace catalog {
inline HWND back,search,category,list,detailTitle,chips,details,open,status;
inline COLORREF chipGround=ui::white; // white on the details card, the page colour below the list
inline std::wstring chipCategory,chipNote;inline int chipNoteTone=0; // the chips under the tool name: its category and what differs from a plain tool
inline bool filling=false,hasNotes=true;inline int tableWidth=0; // hasNotes: some shown tool has a note, so the Notes column shows
inline std::wstring countStatus;
inline const wchar_t* (*blocked)(const workspace::Feature&)=nullptr;
inline std::vector<HWND> controls;
inline const wchar_t* const groupIcons[]={L"Diagnostics",L"Display",L"Power",L"System tools",L"Waymark PE",L"Waymark tools",L"Windows repairs",L"Windows shortcuts",L"Workspace"}; // image index = position here; any other category shares the first
inline int groupIcon(const std::wstring& name){for(int i=0;i<int(_countof(groupIcons));++i)if(name==groupIcons[i])return i;return 0;}
inline const workspace::Feature* selected(){const int row=ListView_GetNextItem(list,-1,LVNI_SELECTED);if(row<0)return nullptr;LVITEMW item{};item.mask=LVIF_PARAM;item.iItem=row;return ListView_GetItem(list,&item)?workspace::find(unsigned(item.lParam)):nullptr;}
inline void selection(){if(filling)return;const auto item=selected();
 SetWindowTextW(detailTitle,item?item->name:L"Select a tool");const std::wstring text=item?item->detail:L"Choose an item in the list to see its purpose and availability.";
 chipCategory=item?item->category:L"";chipNote=item?(workspace::originalScreen(*item)?L"Original screen":item->windows?L"Windows":item->confirm?L"Asks first":L""):L"";chipNoteTone=item&&!workspace::originalScreen(*item)&&!item->windows&&item->confirm?2:0;InvalidateRect(chips,nullptr,FALSE);
 SetWindowTextW(details,text.c_str());SetWindowTextW(open,item&&workspace::originalScreen(*item)?L"Open original screen":L"Open tool");EnableWindow(open,item!=nullptr);
}
// The Notes column is empty for most lists, so it is hidden then and Tool takes the width.
inline void columns(){if(!tableWidth)return;const int total=ui::d(tableWidth-24-18);ListView_SetColumnWidth(list,0,hasNotes?total*70/100:total);ListView_SetColumnWidth(list,1,hasNotes?total*30/100:0);}
inline void fill(bool preserveStatus=false){std::wstring prior(size_t(GetWindowTextLengthW(status)),L'\0');if(!prior.empty())GetWindowTextW(status,prior.data(),int(prior.size()+1));const bool retain=preserveStatus&&prior!=countStatus;const auto old=selected();const unsigned keep=old?old->command:0;wchar_t query[257]{},group[128]{};GetWindowTextW(search,query,257);GetWindowTextW(category,group,128);
 filling=true;SendMessageW(list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(list);int row=0,select=0;
 std::vector<const workspace::Feature*> shown;hasNotes=false;for(const auto& item:workspace::features)if(!workspace::alias(item.command)&&(!wcscmp(group,L"All categories")||!wcscmp(group,item.category))&&workspace::matches(item,query)&&!(blocked&&blocked(item)))shown.push_back(&item); /* availability checks touch the disk, so they run last */
 // Grouped by category (one collapsible group each, with its count), then by name. Only tools that open here are listed.
 std::stable_sort(shown.begin(),shown.end(),[](auto a,auto b){const int c=_wcsicmp(a->category,b->category);return c?c<0:_wcsicmp(a->name,b->name)<0;});
 ListView_RemoveAllGroups(list);std::vector<std::wstring> groups;for(const auto* f:shown)if(groups.empty()||groups.back()!=f->category)groups.push_back(f->category);
 for(size_t g=0;g<groups.size();++g){size_t n=0;for(const auto* f:shown)n+=groups[g]==f->category;grouped::add(list,int(g),grouped::header(groups[g],n),false,groupIcon(groups[g]));}
 for(const auto* found:shown){const auto& item=*found;
  LVITEMW entry{};entry.mask=LVIF_TEXT|LVIF_PARAM|LVIF_GROUPID;entry.iGroupId=int(std::find(groups.begin(),groups.end(),item.category)-groups.begin());entry.iItem=row;entry.pszText=const_cast<wchar_t*>(item.name);entry.lParam=item.command;ListView_InsertItem(list,&entry);
  const wchar_t* note=workspace::originalScreen(item)?L"Original screen":item.windows?L"Windows":item.confirm?L"Asks first":L""; // only what differs from a plain Waymark tool
  ListView_SetItemText(list,row,1,const_cast<wchar_t*>(note));hasNotes|=*note!=0;if(item.command==keep)select=row;++row;
 }
 if(row){ListView_SetItemState(list,select,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(list,select,FALSE);}
 filling=false;SendMessageW(list,WM_SETREDRAW,TRUE,0);if(row)ListView_EnsureVisible(list,select,FALSE); /* group view scrolls only while redrawing */columns();InvalidateRect(list,nullptr,TRUE);selection();const auto text=row?std::to_wstring(row)+(row==1?L" tool shown.":L" tools shown."):L"No matching tools. Try another name or choose All categories.";countStatus=text;SetWindowTextW(status,retain?prior.c_str():countStatus.c_str());
}
inline void fonts(){for(HWND control:controls)SendMessageW(control,WM_SETFONT,(WPARAM)ui::body,TRUE);SendMessageW(detailTitle,WM_SETFONT,(WPARAM)ui::section,TRUE);SendMessageW(status,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);}
// The category and note chips under the tool name (the Home window forwards WM_DRAWITEM here).
inline bool draw(DRAWITEMSTRUCT* d){if(d->CtlID!=610)return false;ui::buffered(d,[](DRAWITEMSTRUCT* item){RECT r=item->rcItem;HBRUSH b=CreateSolidBrush(chipGround);FillRect(item->hDC,&r,b);DeleteObject(b);
  if(!chipCategory.empty()){const RECT used=ui::chip(item->hDC,r,chipCategory,0,true);r.left=used.right+ui::d(8);}if(!chipNote.empty())ui::chip(item->hDC,r,chipNote,chipNoteTone,true);});return true;}
inline void create(HWND window,const wchar_t* (*reason)(const workspace::Feature&)){
 blocked=reason;back=ui::glyphButton(window,L"Back to Home",605,0xE72B);search=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,window,(HMENU)600,nullptr,nullptr);ui::field(search);SendMessageW(search,EM_SETLIMITTEXT,256,0);ui::cue(search,L"Find a tool");
 category=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,window,(HMENU)601,nullptr,nullptr);ui::dropdown(category);SendMessageW(category,CB_ADDSTRING,0,(LPARAM)L"All categories");
 std::vector<std::wstring> categories;for(const auto& item:workspace::features)if(std::find(categories.begin(),categories.end(),item.category)==categories.end())categories.push_back(item.category);std::sort(categories.begin(),categories.end());for(const auto& value:categories)SendMessageW(category,CB_ADDSTRING,0,(LPARAM)value.c_str());SendMessageW(category,CB_SETCURSEL,0,0);
 list=CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER,0,0,1,1,window,(HMENU)602,nullptr,nullptr);ui::polishList(list);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
 grouped::enable(list);grouped::icons(list,{{0xE9D9,RGB(104,72,160)},{0xE7F4,RGB(58,84,170)},{0xE7E8,RGB(71,89,105)},{0xE770,RGB(71,89,105)},{0xE7F8,RGB(20,83,135)},{0xE71D,RGB(20,83,135)},{0xE90F,RGB(0,122,128)},{0xE8A7,RGB(71,89,105)},{0xE713,RGB(71,89,105)}});int column=0;for(const auto label:{L"Tool",L"Notes"}){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<wchar_t*>(label);c.cx=ui::d(180);ListView_InsertColumn(list,column++,&c);}
 detailTitle=ui::text(window,L"",609,ui::section);chips=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,(HMENU)610,nullptr,nullptr);details=ui::text(window,L"",603);open=ui::button(window,L"Open tool",604,true);status=ui::text(window,L"",606,ui::captionFont);ui::secondary(status);
 controls={back,search,category,list,detailTitle,chips,details,open,status};fonts();fill();for(HWND control:controls)ShowWindow(control,SW_HIDE);
}
inline void visible(bool show){for(HWND control:controls)ShowWindow(control,show?SW_SHOWNA:SW_HIDE);}
inline void layout(HWND window,int width,int height){
 ui::place(back,width-192,24,168,34);ui::place(search,24,88,width-308,34);ui::place(category,width-264,88,240,280);{RECT closed{};GetWindowRect(category,&closed);const int selection=int(SendMessageW(category,CB_GETITEMHEIGHT,(WPARAM)-1,0));SendMessageW(category,CB_SETITEMHEIGHT,(WPARAM)-1,std::max(1,selection+ui::d(34)-int(closed.bottom-closed.top)));} // closed height 34, level with the search field

 ui::clearCards(window);tableWidth=width-48;
 if(width>=1000&&height>=600){chipGround=ui::white;const int panelX=width-332;tableWidth=panelX-38;ui::card(window,panelX,136,308,height-224);ui::card(window,24,136,tableWidth,height-224);ui::place(list,36,148,tableWidth-24,height-248);ui::place(detailTitle,panelX+20,156,268,52);ui::place(chips,panelX+20,212,268,28);ui::place(details,panelX+20,252,268,height-416);ui::place(open,panelX+20,height-144,268,36);ui::place(status,28,height-64,width-56,44);}
 else{chipGround=ui::ground;const int bottom=height-152;ui::card(window,24,136,tableWidth,std::max(104,bottom-136));ui::place(list,36,148,tableWidth-24,std::max(80,bottom-160));ui::place(detailTitle,28,height-140,width-56,26);ui::place(chips,28,height-112,width-56-228,26);ui::place(details,28,height-82,width-56-228,40);ui::place(status,28,height-36,width-56,20);ui::place(open,width-228,height-104,204,36);}
 {RECT wr{},ri{};GetWindowRect(list,&wr);const int tall=int(wr.bottom-wr.top);int fit=0;bool cut=false;for(int n=0,c=ListView_GetItemCount(list);n<c;++n)if(ListView_GetItemRect(list,n,&ri,LVIR_BOUNDS)&&ri.top<tall){if(ri.bottom<=tall)fit=std::max(fit,int(ri.bottom));else cut=true;}if(cut&&fit>0)SetWindowPos(list,nullptr,0,0,wr.right-wr.left,fit,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);} // whole rows: no half row at the bottom
 columns();const int selectedRow=ListView_GetNextItem(list,-1,LVNI_SELECTED);if(selectedRow>=0)ListView_EnsureVisible(list,selectedRow,FALSE);ui::laidOut(window);
}
}
