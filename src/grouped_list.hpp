#pragma once
// Grouped report lists shared by WayFix, WayClean, WayStart and Event Log: collapsible category
// groups that show their row count (and how many need attention), and one status column drawn as a coloured pill.
#include "native_ui.hpp"
#include <string>
#include <initializer_list>
#include <utility>

namespace grouped {
// Group view on, flicker-free painting; the caller still creates columns and calls ui::polishList.
inline void enable(HWND list){ListView_EnableGroupView(list,TRUE);ListView_SetExtendedListViewStyleEx(list,LVS_EX_DOUBLEBUFFER,LVS_EX_DOUBLEBUFFER);}
// "Network  ·  4" or "Network  ·  4  ·  2 need attention"
inline std::wstring header(const std::wstring& name,size_t count,size_t flagged=0,const wchar_t* flaggedWords=L"need attention"){
 if(flagged==1&&!wcscmp(flaggedWords,L"need attention"))flaggedWords=L"needs attention";
 std::wstring h=name+L"  \x00B7  "+std::to_wstring(count);if(flagged)h+=L"  \x00B7  "+std::to_wstring(flagged)+L" "+flaggedWords;return h;}
// Category icons for the group headers: one Segoe glyph per image index, drawn in its colour on the white list ground (no alpha, so
// nothing depends on how the glyph was antialiased). Call again after a DPI change; the list frees the old image list.
// The glyph of each image index, per list, for the house-drawn headers (drawHeader).
inline std::vector<std::pair<HWND,std::wstring>>& glyphSets(){static std::vector<std::pair<HWND,std::wstring>> sets;return sets;}
inline void icons(HWND list,std::initializer_list<std::pair<wchar_t,COLORREF>> items){if(!ui::glyphFace()||!items.size())return;const int size=ui::d(16);
 {std::wstring glyphs;for(const auto& item:items)glyphs+=item.first;auto& sets=glyphSets();auto at=std::find_if(sets.begin(),sets.end(),[list](const auto& s){return s.first==list;});if(at==sets.end())sets.push_back({list,glyphs});else at->second=glyphs;}
 HIMAGELIST images=ImageList_Create(size,size,ILC_COLOR24,int(items.size()),0);if(!images)return;HDC screen=GetDC(nullptr);HDC mem=CreateCompatibleDC(screen);
 for(const auto& item:items){HBITMAP bitmap=CreateCompatibleBitmap(screen,size,size);auto old=SelectObject(mem,bitmap);RECT all{0,0,size,size};HBRUSH ground=CreateSolidBrush(ui::white);FillRect(mem,&all,ground);DeleteObject(ground);
  ui::glyph(mem,all,item.first,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):item.second,14);SelectObject(mem,old);ImageList_Add(images,bitmap,nullptr);DeleteObject(bitmap);}
 DeleteDC(mem);ReleaseDC(nullptr,screen);if(auto previous=ListView_SetImageList(list,images,LVSIL_GROUPHEADER))ImageList_Destroy(previous);}
inline void add(HWND list,int id,const std::wstring& text,bool collapsed=false,int image=-1){std::wstring copy=text;LVGROUP g{};g.cbSize=sizeof(g);g.mask=LVGF_HEADER|LVGF_GROUPID|LVGF_STATE;g.pszHeader=copy.data();g.iGroupId=id;if(image>=0){g.mask|=LVGF_TITLEIMAGE;g.iTitleImage=image;}
 g.stateMask=LVGS_COLLAPSIBLE|LVGS_COLLAPSED;g.state=LVGS_COLLAPSIBLE|(collapsed?LVGS_COLLAPSED:0);ListView_InsertGroup(list,-1,&g);}
inline bool collapsed(HWND list,int id){return ListView_GetGroupState(list,id,LVGS_COLLAPSED)==LVGS_COLLAPSED;}
// Group headers in house style instead of Explorer's blue text and rule: the category glyph in the accent colour, the name in
// semibold ink, the count muted, a "need attention" part in the warning colour, the house chevron where the list's collapse
// button sits (right), and one hairline under the header. The list keeps hit testing, keyboard and collapse; High Contrast keeps the stock header.
inline bool drawHeader(LPARAM lp,LRESULT& result,HWND list){
 auto c=reinterpret_cast<NMLVCUSTOMDRAW*>(lp);if(c->nmcd.hdr.hwndFrom!=list||c->nmcd.hdr.code!=NM_CUSTOMDRAW||c->nmcd.dwDrawStage!=CDDS_PREPAINT||c->dwItemType!=LVCDI_GROUP||ui::highContrast)return false;
 wchar_t text[256]{};LVGROUP g{};g.cbSize=sizeof(g);g.mask=LVGF_HEADER|LVGF_STATE|LVGF_TITLEIMAGE;g.pszHeader=text;g.cchHeader=256;g.stateMask=LVGS_COLLAPSED;g.iTitleImage=-1;ListView_GetGroupInfo(list,int(c->nmcd.dwItemSpec),&g);
 HDC dc=c->nmcd.hdc;const RECT r=c->rcText;HBRUSH back=CreateSolidBrush((c->nmcd.uItemState&CDIS_HOT)?ui::tintSoft():ui::white);FillRect(dc,&r,back);DeleteObject(back);
 RECT rule{r.left+ui::d(6),r.bottom-1,r.right-ui::d(6),r.bottom};HBRUSH line=CreateSolidBrush(ui::hairline());FillRect(dc,&rule,line);DeleteObject(line);
 int x=r.left+ui::d(8);
 for(const auto& set:glyphSets())if(set.first==list&&g.iTitleImage>=0&&size_t(g.iTitleImage)<set.second.size()){ui::glyph(dc,RECT{x,r.top,x+ui::d(18),r.bottom},set.second[size_t(g.iTitleImage)],ui::accent,14);x+=ui::d(26);}
 const RECT chevron{r.right-ui::d(30),r.top,r.right-ui::d(8),r.bottom};SetBkMode(dc,TRANSPARENT);
 const std::wstring all=text,dot=L"  \x00B7  ";COLORREF tint,warning;ui::tone(2,tint,warning);size_t from=0;for(int part=0;from<=all.size();++part){
  const size_t end=all.find(dot,from);const std::wstring piece=all.substr(from,end==std::wstring::npos?std::wstring::npos:end-from);
  if(part){auto old=SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);RECT d{x,r.top,chevron.left,r.bottom-1};DrawTextW(dc,L" \x00B7 ",-1,&d,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);RECT m{};DrawTextW(dc,L" \x00B7 ",-1,&m,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);x+=m.right-m.left;SelectObject(dc,old);}
  auto old=SelectObject(dc,part?ui::body:ui::strong);SetTextColor(dc,part==0?ui::ink:part==1?ui::muted:warning);RECT t{x,r.top,chevron.left-ui::d(6),r.bottom-1};
  DrawTextW(dc,piece.c_str(),-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);RECT m{};DrawTextW(dc,piece.c_str(),-1,&m,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);x+=m.right-m.left;SelectObject(dc,old);
  if(end==std::wstring::npos)break;from=end+dot.size();}
 ui::glyph(dc,chevron,(g.state&LVGS_COLLAPSED)?0xE70D:0xE70E,ui::muted,10);
 if(c->nmcd.uItemState&CDIS_FOCUS){RECT f=r;InflateRect(&f,-ui::d(2),-ui::d(2));DrawFocusRect(dc,&f);}
 result=CDRF_SKIPDEFAULT;return true;}
// The list's centred empty text ("Nothing scanned yet. Choose Scan."); returns false for other notifications.
inline bool emptyText(LPARAM lp,LRESULT& result,HWND list,const wchar_t* text){auto h=reinterpret_cast<NMHDR*>(lp);if(h->hwndFrom!=list||h->code!=LVN_GETEMPTYMARKUP)return false;auto m=reinterpret_cast<NMLVEMPTYMARKUP*>(lp);m->dwFlags=EMF_CENTERED;wcsncpy_s(m->szMarkup,text,_TRUNCATE);result=TRUE;return true;}
// The parent forwards WM_NOTIFY here. level(row) gives the pill tone for that row's status cell (0 information,
// 1 good, 2 warning, 3 problem), -1 to draw the cell as plain text, or -2 for quiet muted text ("Run if needed"). Returns false for other notifications.
// Any number of pill columns: level(row,column) as above, -1 for columns drawn normally.
template<class Level> bool drawCells(LPARAM lp,LRESULT& result,HWND list,Level level){
 auto c=reinterpret_cast<NMLVCUSTOMDRAW*>(lp);if(c->nmcd.hdr.hwndFrom!=list||c->nmcd.hdr.code!=NM_CUSTOMDRAW)return false;if(drawHeader(lp,result,list))return true;result=CDRF_DODEFAULT;
 if(c->nmcd.dwDrawStage==CDDS_PREPAINT){result=CDRF_NOTIFYITEMDRAW;return true;}
 if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT){result=CDRF_NOTIFYSUBITEMDRAW;return true;}
 if(c->nmcd.dwDrawStage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM)||ui::highContrast)return true;
 const int row=int(c->nmcd.dwItemSpec),column=c->iSubItem,tone=level(row,column);if(tone==-2){c->clrText=ui::tokenColor(RGB(118,132,146),COLOR_GRAYTEXT);result=CDRF_NEWFONT;return true;}if(tone<0)return true; // -2: quiet muted text, no pill
 RECT r{};if(!ListView_GetSubItemRect(list,row,column,LVIR_BOUNDS,&r))return true;
 if(column==0){ // The first subitem's bounds include the row, so use the header for its horizontal bounds.
  const HWND header=ListView_GetHeader(list);RECT cell{};
  if(!header||!Header_GetItemRect(header,column,&cell))return true;
  MapWindowPoints(header,list,reinterpret_cast<POINT*>(&cell),2);r.left=cell.left;r.right=cell.right;
 }
 wchar_t text[128]{};ListView_GetItemText(list,row,column,text,128);if(!*text)return true;
 r.left+=ui::d(6);const RECT pill=ui::chip(c->nmcd.hdc,r,text,tone,true,true);
 if(pill.right>pill.left)result=CDRF_SKIPDEFAULT;
 return true;}
template<class Level> bool drawStatus(LPARAM lp,LRESULT& result,HWND list,int column,Level level){return drawCells(lp,result,list,[&](int row,int col){return col==column?level(row):-1;});}
}
