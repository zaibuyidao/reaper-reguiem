#include <windows.h>
#include <commctrl.h>
#include <cmath>
#include "sizes.hpp"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace media::sizes {
namespace {
INT_PTR CALLBACK settingsDialog(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if(msg==WM_INITDIALOG || msg==WM_DPICHANGED)SetTimer(h,301,1,nullptr);
    if(msg==WM_TIMER && w==301) {
        KillTimer(h,w);
        // REAPER finishes theming the edit controls after WM_INITDIALOG.
        // Apply the centered formatting rectangle after the last resize.
        for(int id:{1101,1111,1121,1131}) {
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
                r.left=2;
                r.right-=2;
                SendMessageW(edit,EM_SETRECT,0,LPARAM(&r));
            }
        }
        return TRUE;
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
HWND ucsTree{};
HIMAGELIST originalIcons{},icons{};
HFONT headerFont{},compact{};
int iconHeight{};
int requestedHeight{};
UINT nativeIndent{};

// In the 12 px reference drawing a 1 px stroke joins (-2.5,-1.25),
// (0,1.25) and (2.5,-1.25). Rasterize once per size, including at fractional
// display scales. The closed arrow uses the same coverage rotated 90 degrees.
struct Chevron {
    double scale{};
    int radius{};
    HDC source{};
    HBITMAP bitmap{};
    COLORREF color{};

    void reset() {
        if(source)DeleteDC(source);
        if(bitmap)DeleteObject(bitmap);
        source=nullptr;
        bitmap=nullptr;
    }
    bool prepare(HDC dc,COLORREF ink) {
        if(source && color==ink)return true;
        reset();
        color=ink;
        radius=int(std::ceil(3*scale));
        int width=2*radius;
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof(header);header.biWidth=width;header.biHeight=-2*width;
        header.biPlanes=1;header.biBitCount=32;
        void* data{};
        source=CreateCompatibleDC(dc);
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
        if(!source || !bitmap || !SelectObject(source,bitmap)){reset();return false;}
        auto pixels=static_cast<DWORD*>(data);
        constexpr int samples=8;
        for(int y=0;y<width;++y)for(int x=0;x<width;++x) {
            int hits=0;
            for(int j=0;j<samples;++j)for(int i=0;i<samples;++i) {
                double u=std::abs(x-radius+(i+.5)/samples)/scale;
                double v=(y-radius+(j+.5)/samples)/scale;
                // Distance to the nearer arm, with round caps at the ends.
                double t=std::clamp((u-v+1.25)/2,0.,2.5);
                double dx=u-t,dy=v-(1.25-t);
                if(dx*dx+dy*dy<=.25)++hits;
            }
            // Two premultiplied sprites, down and right. Transparent pixels
            // at the ends preserve the native lines next to larger arrows.
            auto channel=[&](DWORD c){return (hits*c+samples*samples/2)/(samples*samples);};
            DWORD pixel=(channel(255)<<24)|(channel(GetRValue(ink))<<16)|
                        (channel(GetGValue(ink))<<8)|channel(GetBValue(ink));
            pixels[y*width+x]=pixels[(2*width-1-x)*width+y]=pixel;
        }
        return true;
    }
} arrow;

// TVGIPR_BUTTON includes the full hit area and parts of the native dotted
// lines. Replace only the glyph in the middle, leaving the rest to Windows.
void drawArrow(HWND tree,HDC dc,HTREEITEM item) {
    TVITEMW node{};
    node.hItem=item;
    node.mask=TVIF_CHILDREN|TVIF_STATE;
    node.stateMask=TVIS_EXPANDED;
    if(!TreeView_GetItem(tree,&node) || !node.cChildren)return;
    RECT button{};
    TVGETITEMPARTRECTINFO part{item,&button,TVGIPR_BUTTON};
    if(!SendMessageW(tree,TVM_GETITEMPARTRECT,0,LPARAM(&part)) || !RectVisible(dc,&button))return;

    // The button rect is clipped at the viewport edge. Windows reuses those
    // pixels when scrolling, so center the glyph on the full row even when
    // only part of it is visible. The DC clips the actual drawing.
    RECT row{};
    if(!TreeView_GetItemRect(tree,item,&row,FALSE))return;
    button.top=row.top;
    button.bottom=row.bottom;
    const int w=button.right-button.left,h=button.bottom-button.top;
    auto bg=TreeView_GetBkColor(tree),fg=TreeView_GetTextColor(tree);
    if(bg==CLR_NONE)bg=GetSysColor(COLOR_WINDOW);
    if(fg==CLR_NONE)fg=GetSysColor(COLOR_WINDOWTEXT);
    if(!arrow.prepare(dc,fg))return;
    // Stay inside the native button even with compact rows.
    const int r=std::min({arrow.radius,w/2,h/2}),n=2*r,sourceSize=2*arrow.radius;
    if(!r)return;
    // The tree aligns the button center to the dotted line's two-pixel grid.
    const int cx=button.left+w/2,cy=button.top+((h/2+1)&~1);
    const int half=std::min({(w-2)/2,(h-3)/2,MulDiv(4,GetDpiForWindow(tree),96)});
    // Clear the line ends up to 1.5 arrow radii from the center. Leave the
    // row boundary intact so compact rows can still share a connector dot.
    const double drawnScale=arrow.scale*r/arrow.radius;
    const int clearY=std::clamp(int(4.5*drawnScale),half,(h-1)/2);
    // A wider button can expose a horizontal connector dot next to the
    // label. Keep the gap clear without touching the label or selection.
    RECT glyph{cx-half,std::max<LONG>(button.top,cy-clearY),
               button.right,std::min<LONG>(button.bottom,cy+clearY+1)};
    auto previous=SetDCBrushColor(dc,bg);
    FillRect(dc,&glyph,HBRUSH(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,previous);
    AlphaBlend(dc,cx-r,cy-r,n,n,arrow.source,0,(node.state&TVIS_EXPANDED)?0:sourceSize,sourceSize,sourceSize,
               {AC_SRC_OVER,0,255,AC_SRC_ALPHA});
}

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
void setUcsTree(HWND tree) {
    ucsTree=tree;
    if(!tree || !IsWindow(sidebar.hwnd))return;
    auto font=SendMessage(sidebar.hwnd,WM_GETFONT,0,0);
    if(SendMessage(tree,WM_GETFONT,0,0)!=font)SendMessage(tree,WM_SETFONT,font,FALSE);
    auto indent=TreeView_GetIndent(sidebar.hwnd);
    if(TreeView_GetIndent(tree)!=indent)TreeView_SetIndent(tree,indent);
    InvalidateRect(tree,nullptr,TRUE);
}
LRESULT drawSidebar(const NMCUSTOMDRAW& draw,LRESULT result) {
    const auto tree=draw.hdr.hwndFrom;
    if(tree!=ucsTree && (tree!=sidebar.hwnd || !arrow.scale))return result;
    if(draw.dwDrawStage==CDDS_PREPAINT)return result|CDRF_NOTIFYITEMDRAW;
    if(draw.dwDrawStage!=CDDS_ITEMPREPAINT && draw.dwDrawStage!=CDDS_ITEMPOSTPAINT)return result;
    auto item=reinterpret_cast<HTREEITEM>(draw.dwItemSpec);
    // Move the native leaf by one level only while painting it. Keep
    // the category's own disclosure button and root gutter unchanged.
    bool leaf=tree==ucsTree && TreeView_GetParent(tree,item);
    if(draw.dwDrawStage==CDDS_ITEMPREPAINT){
        if(leaf)OffsetViewportOrgEx(draw.hdc,-int(TreeView_GetIndent(tree)),0,nullptr);
        return result|CDRF_NOTIFYPOSTPAINT;
    }
    if(leaf)OffsetViewportOrgEx(draw.hdc,TreeView_GetIndent(tree),0,nullptr);
    else if(arrow.scale)drawArrow(tree,draw.hdc,item);
    return result;
}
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
    double scale=double(v[3])*dpi/(12*96);
    if((side!=sidebar.pixels || scale!=arrow.scale) && IsWindow(sidebar.hwnd)) {
        sidebar.resize(side);
        if(scale!=arrow.scale) {
            arrow.reset();
            arrow.scale=scale;
            // Allow for the wider glyph plus one extra pixel of clearance
            // at twice the default size. Keep the native hit areas aligned.
            const int growth=std::max(0,int(std::ceil(3*scale)-std::ceil(3.*dpi/96)));
            const int padding=MulDiv(std::max(0,v[3]-defaults[3]),dpi,12*96);
            const UINT indent=nativeIndent+2*(growth+padding);
            if(nativeIndent && TreeView_GetIndent(sidebar.hwnd)!=indent)
                TreeView_SetIndent(sidebar.hwnd,indent);
        }
        InvalidateRect(sidebar.hwnd,nullptr,TRUE);
        if(IsWindow(ucsTree))setUcsTree(ucsTree);
    }
}
void attach(HWND explorer,HWND list) {
    defaults[1]=files.init(list);
    defaults[2]=sidebar.init(GetDlgItem(explorer,1000));
    defaults[3]=12;
    nativeIndent=TreeView_GetIndent(sidebar.hwnd);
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
    compact=nullptr;requestedHeight=0;arrow.reset();arrow.scale=0;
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
