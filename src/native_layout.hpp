#pragma once
#include <algorithm>
#include <vector>
namespace layout {
struct Box {int x,y,w,h;};
struct Tiles {std::vector<int> labels;std::vector<Box> tiles;int footer=0,height=0;};
// Launcher tiles below an optional notice and an optional strip (its height in DIP): each group has a label, then tiles in 2 columns (3 from 1000 DIP).
inline Tiles tiles(int width,const std::vector<int>&groups,bool notice,int strip=0){Tiles t;const int columns=width>=1000?3:2,gap=14,w=(width-48-gap*(columns-1))/columns,h=112;int y=84+(notice?60:0)+strip;
 for(int n:groups){t.labels.push_back(y);y+=34;for(int k=0;k<n;++k)t.tiles.push_back({24+(k%columns)*(w+gap),y+(k/columns)*(h+gap),w,h});y+=(n+columns-1)/columns*(h+gap)+2;}t.footer=y;t.height=y+56;return t;}
struct Network {int width,height,span,tableHeight,detailsY,noticeY,summaryY,tableTop,detailHeight,folderY,filterY,installY;bool wrapped,banner;};
inline Network network(int width,int height){bool wrapped=width<800,banner=height>=560;int extra=banner?52:0,summary=(wrapped?172:132)+extra,top=summary+60,details=height<460?36:height<500?64:100;int table=std::max(48,height-top-24-28-details-92);return {width,height,width-48,table,top+table+24,height-62,summary,top,details,(wrapped?128:84)+extra,(wrapped?130:90)+extra,height-52,wrapped,banner};} // banner: the notice becomes the 44-DIP band at y=84, the buttons drop 52 and Install moves to the bottom row
}
