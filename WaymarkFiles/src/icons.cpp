#include "waymark.hpp"
#include "icon_pixels.hpp"
#include <shellapi.h>

HIMAGELIST BuildFileIcons(unsigned size) {
    if (size<8 || size>128) return nullptr;
    HIMAGELIST images=ImageList_Create(static_cast<int>(size),static_cast<int>(size),ILC_COLOR32|ILC_MASK,2,2);
    if (!images) images=ImageList_Create(static_cast<int>(size),static_cast<int>(size),ILC_COLOR24|ILC_MASK,2,2);
    if (!images) return nullptr;
    ImageList_SetBkColor(images,CLR_NONE);
    for (unsigned kind=0;kind<4;++kind) {
        BITMAPINFO info={}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=static_cast<LONG>(size); info.bmiHeader.biHeight=-static_cast<LONG>(size);
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        void* bits=nullptr;
        HBITMAP color=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        struct MonoInfo { BITMAPINFOHEADER header; RGBQUAD palette[2]; } mono={};
        mono.header.biSize=sizeof(BITMAPINFOHEADER); mono.header.biWidth=static_cast<LONG>(size);
        mono.header.biHeight=-static_cast<LONG>(size); mono.header.biPlanes=1; mono.header.biBitCount=1; mono.header.biCompression=BI_RGB;
        mono.palette[1].rgbRed=255; mono.palette[1].rgbGreen=255; mono.palette[1].rgbBlue=255;
        void* maskBits=nullptr;
        HBITMAP mask=CreateDIBSection(nullptr,reinterpret_cast<BITMAPINFO*>(&mono),DIB_RGB_COLORS,&maskBits,nullptr,0);
        bool ready=color && bits && mask && maskBits && RenderFileIcon(static_cast<unsigned int*>(bits),size,kind);
        if (ready) {
            unsigned stride=((size+31)/32)*4;
            auto m=static_cast<BYTE*>(maskBits); auto pixels=static_cast<unsigned int*>(bits);
            for (unsigned i=0;i<stride*size;++i) m[i]=0;
            for (unsigned y=0;y<size;++y) for (unsigned x=0;x<size;++x) {
                if (!(pixels[y*size+x]>>24)) m[y*stride+x/8]|=static_cast<BYTE>(0x80u>>(x%8));
            }
            ready=ImageList_Add(images,color,mask)==static_cast<int>(kind);
        }
        if (color) DeleteObject(color);
        if (mask) DeleteObject(mask);
        if (!ready) { ImageList_Destroy(images); return nullptr; }
    }
    if (ImageList_GetImageCount(images)!=4) { ImageList_Destroy(images); return nullptr; }
    // Ask Windows for its familiar folder, document, disk and computer artwork.
    // Keep the built-in pixel fallback for minimal WinPE shells.
    wchar_t system[MAX_PATH]={};GetSystemDirectoryW(system,MAX_PATH);
    auto library=Join(system,L"shell32.dll");HMODULE shell=library ? LoadLibraryW(library) : nullptr;Release(library);
    if(shell){
        auto stock=reinterpret_cast<decltype(&SHGetStockIconInfo)>(reinterpret_cast<ULONG_PTR>(GetProcAddress(shell,"SHGetStockIconInfo")));
        const SHSTOCKICONID kinds[]={SIID_FOLDER,SIID_DOCNOASSOC,SIID_DRIVEFIXED,SIID_DESKTOPPC};
        if(stock)for(int i=0;i<4;++i){SHSTOCKICONINFO info={};info.cbSize=sizeof(info);if(SUCCEEDED(stock(kinds[i],SHGSI_ICON|(size>20?SHGSI_LARGEICON:SHGSI_SMALLICON),&info))){ImageList_ReplaceIcon(images,i,info.hIcon);DestroyIcon(info.hIcon);}}
        FreeLibrary(shell);
    }
    return images;
}

bool TestNativeIcons() {
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&common)) return false;
    const unsigned sizes[]={16,18,24,27,32,36};
    for (unsigned size:sizes) {
        HIMAGELIST images=BuildFileIcons(size); if (!images) return false;
        BITMAPINFO info={}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=static_cast<LONG>(size); info.bmiHeader.biHeight=-static_cast<LONG>(size);
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32;
        void* bits=nullptr; HBITMAP bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        HDC dc=CreateCompatibleDC(nullptr); bool ok=bitmap && bits && dc;
        HGDIOBJ previous=nullptr;
        if (ok) previous=SelectObject(dc,bitmap);
        for (int kind=0;ok && kind<4;++kind) {
            auto pixels=static_cast<unsigned int*>(bits);
            for (unsigned i=0;i<size*size;++i) pixels[i]=0xffffffffu;
            ok=ImageList_Draw(images,kind,dc,0,0,ILD_TRANSPARENT)!=FALSE;
            GdiFlush(); unsigned visible=0;
            for (unsigned i=0;i<size*size;++i) if ((pixels[i]&0x00ffffffu)!=0x00ffffffu) ++visible;
            ok=ok && visible>size;
        }
        if (previous) SelectObject(dc,previous);
        if (dc) DeleteDC(dc);
        if (bitmap) DeleteObject(bitmap);
        ImageList_Destroy(images); if (!ok) return false;
    }
    HIMAGELIST images=BuildFileIcons(16); if (!images) return false;
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Waymark icon self-test",WS_OVERLAPPED,0,0,100,100,nullptr,nullptr,instance,nullptr);
    HWND a=parent ? CreateWindowExW(0,WC_LISTVIEWW,L"",WS_CHILD|LVS_REPORT|LVS_SHAREIMAGELISTS,0,0,50,50,parent,nullptr,instance,nullptr) : nullptr;
    HWND b=parent ? CreateWindowExW(0,WC_LISTVIEWW,L"",WS_CHILD|LVS_REPORT|LVS_SHAREIMAGELISTS,0,0,50,50,parent,nullptr,instance,nullptr) : nullptr;
    bool ok=a && b;
    if (ok) {
        ListView_SetImageList(a,images,LVSIL_SMALL); ListView_SetImageList(b,images,LVSIL_SMALL);
        DestroyWindow(a); a=nullptr;
        ok=ImageList_GetImageCount(ListView_GetImageList(b,LVSIL_SMALL))==4;
    }
    if (parent) DestroyWindow(parent);
    if (ImageList_GetImageCount(images)!=4) ok=false;
    ImageList_Destroy(images); return ok;
}
