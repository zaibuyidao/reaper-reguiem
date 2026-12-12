#include <windows.h>
#include <commctrl.h>
#include "sizes.hpp"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace media::sizes {
namespace {
INT_PTR CALLBACK settingsDialog(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if(msg==WM_INITDIALOG || msg==WM_DPICHANGED) {
        // EM_SETRECT needs ES_MULTILINE. Keep the formatting area one line
        // high so the caret, selection and digits share the same center.
        for(int id:{1101,1111,1121}) {
            HWND edit=GetDlgItem(h,id);
            HDC dc=GetDC(edit);
            auto old=SelectObject(dc,HFONT(SendMessageW(edit,WM_GETFONT,0,0)));
            TEXTMETRICW tm{};
            GetTextMetricsW(dc,&tm);
            SelectObject(dc,old);
            ReleaseDC(edit,dc);
            RECT r{};
            GetClientRect(edit,&r);
            if(tm.tmHeight>0 && tm.tmHeight<=r.bottom) {
                r.top=(r.bottom-tm.tmHeight)/2;
                r.bottom=r.top+tm.tmHeight;
                SendMessageW(edit,EM_SETRECT,0,LPARAM(&r));
            }
        }
    }
    return dialogProc(h,msg,w,l);
}

struct Control {
    HWND hwnd{};
    HFONT original{},custom{};
    LOGFONTW face{};
    int pixels{};
    int init(HWND h) {
        hwnd=h;
        original=HFONT(SendMessageW(h,WM_GETFONT,0,0));
        if(!GetObjectW(original,sizeof(face),&face))
            GetObjectW(GetStockObject(DEFAULT_GUI_FONT),sizeof(face),&face);
        return MulDiv(std::abs(face.lfHeight),96,h?GetDpiForWindow(h):96);
    }
    void resize(int next) {
        if(next==pixels)return;
        HFONT font{};
        if(next) {
            auto f=face;
            f.lfHeight=-next;
            f.lfOutPrecision=OUT_TT_ONLY_PRECIS;
            font=CreateFontIndirectW(&f);
            if(!font)return;
        }
        if(IsWindow(hwnd))SendMessageW(hwnd,WM_SETFONT,WPARAM(font?font:original),FALSE);
        if(custom)DeleteObject(custom);
        custom=font;
        pixels=next;
    }
} files,sidebar;
HIMAGELIST originalIcons{},icons{};
HFONT headerFont{},compact{};
int iconHeight{};
int requestedHeight{};

// A report view takes its row height from the larger of the small icons
// and the text. Pad copies of REAPER's icons without modifying its image list.
HIMAGELIST paddedIcons(int height) {
    int w=1,h=1;
    if(originalIcons && !ImageList_GetIconSize(originalIcons,&w,&h))return nullptr;
    int count=originalIcons?ImageList_GetImageCount(originalIcons):0;
    auto result=ImageList_Create(w,height,ILC_COLOR32|ILC_MASK,count,1);
    if(!result || !count)return result;
    HDC screen=GetDC(files.hwnd),dc=CreateCompatibleDC(screen);
    auto bitmap=CreateCompatibleBitmap(screen,w,height);
    ReleaseDC(files.hwnd,screen);
    auto old=SelectObject(dc,bitmap);
    const auto key=RGB(255,0,255);
    RECT area{0,0,w,height};
    SetDCBrushColor(dc,key);
    for(int i=0;i<count;++i) {
        FillRect(dc,&area,HBRUSH(GetStockObject(DC_BRUSH)));
        auto icon=ImageList_GetIcon(originalIcons,i,ILD_TRANSPARENT);
        int size=std::min(h,height),width=MulDiv(w,size,h);
        bool ok=icon && DrawIconEx(dc,(w-width)/2,(height-size)/2,icon,width,size,0,nullptr,DI_NORMAL);
        if(icon)DestroyIcon(icon);
        SelectObject(dc,old);
        if(!ok || ImageList_AddMasked(result,bitmap,key)<0) {
            ImageList_Destroy(result);result=nullptr;break;
        }
        SelectObject(dc,bitmap);
    }
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return result;
}
void setHeight(int height) {
    if(height==iconHeight)return;
    auto next=height?paddedIcons(height):nullptr;
    if(height && !next)return;
    if(IsWindow(files.hwnd))ListView_SetImageList(files.hwnd,next?next:originalIcons,LVSIL_SMALL);
    if(icons)ImageList_Destroy(icons);
    icons=next;iconHeight=height;
}
}
HFONT paintFont() { return compact?(files.custom?files.custom:files.original):nullptr; }
void apply(const Values& v) {
    auto list=files.hwnd;
    if(!IsWindow(list))return;
    int dpi=GetDpiForWindow(list);
    int text=MulDiv(v[1],dpi,96),side=MulDiv(v[2],dpi,96);
    int height=v[0]?MulDiv(v[0],dpi,96)-1:0;
    if(text!=files.pixels || height!=requestedHeight) {
        int top=ListView_GetTopIndex(list);
        if(compact) {
            SendMessageW(list,WM_SETFONT,WPARAM(paintFont()),FALSE);
            DeleteObject(compact);
            compact=nullptr;
        }
        files.resize(text);
        requestedHeight=height;
        // The report control reserves extra leading. For compact rows let
        // the icons set the geometry and use the real font at item paint.
        if(height && height<MulDiv(defaults[0],dpi,96)-1) {
            HDC dc=GetDC(list);
            auto old=SelectObject(dc,files.custom?files.custom:files.original);
            TEXTMETRICW tm{};
            GetTextMetricsW(dc,&tm);
            SelectObject(dc,old);
            ReleaseDC(list,dc);
            height=std::max(height,int(tm.tmHeight)-1);
            auto f=files.face;
            f.lfHeight=-4;
            compact=CreateFontIndirectW(&f);
            if(compact)SendMessageW(list,WM_SETFONT,WPARAM(compact),FALSE);
        }
        SendMessageW(ListView_GetHeader(list),WM_SETFONT,WPARAM(headerFont),TRUE);
        setHeight(height);
        if(top>0 && top<ListView_GetItemCount(list))ListView_EnsureVisible(list,top,FALSE);
        RedrawWindow(list,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    if(side!=sidebar.pixels && IsWindow(sidebar.hwnd)) {
        sidebar.resize(side);
        InvalidateRect(sidebar.hwnd,nullptr,TRUE);
    }
}
void attach(HWND explorer,HWND list) {
    defaults[1]=files.init(list);
    defaults[2]=sidebar.init(GetDlgItem(explorer,1000));
    headerFont=HFONT(SendMessageW(ListView_GetHeader(list),WM_GETFONT,0,0));
    originalIcons=ListView_GetImageList(list,LVSIL_SMALL);
    RECT r{};
    int w=0,h=0;
    if(originalIcons)ImageList_GetIconSize(originalIcons,&w,&h);
    int row=ListView_GetItemRect(list,0,&r,LVIR_BOUNDS)?r.bottom-r.top:
        std::max(h+1,int(HIWORD(ListView_GetItemSpacing(list,TRUE))));
    defaults[0]=MulDiv(row,96,GetDpiForWindow(list));
    apply(saved);
}
void detach() {
    if(!files.hwnd)return;
    apply({});
    setHeight(0);
    if(compact)DeleteObject(compact);
    compact=nullptr;requestedHeight=0;
    files.resize(0);sidebar.resize(0);
    files={};sidebar={};originalIcons=nullptr;
}
void show(HWND owner) {
    if(editing || !files.hwnd)return;
    editing=true;
    DialogBoxW(HINSTANCE(&__ImageBase),MAKEINTRESOURCEW(301),owner,settingsDialog);
    apply(saved);
    editing=false;
}
}
