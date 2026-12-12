#include "sizes.hpp"

namespace media::sizes {
namespace {
HWND list{},tree{};
HFONT original{},sideOriginal{},layout{},text{},side{};
Values active{};
WNDPROC treeProc{};
int rowHeight{},arrowSize{};
int scale(int x) {return (x*SWELL_GetScaling256()+128)/256;}
int logical(int x) {return (x*256+SWELL_GetScaling256()/2)/SWELL_GetScaling256();}
TEXTMETRIC metrics(HFONT font) {
    auto dc=SWELL_CreateMemContext(nullptr,1,1);
    auto old=SelectObject(dc,font);
    TEXTMETRIC tm{};
    GetTextMetrics(dc,&tm);
    SelectObject(dc,old);
    SWELL_DeleteGfxContext(dc);
    return tm;
}
HFONT makeFont(int height) {
    return CreateFont(height,0,0,0,FW_NORMAL,0,0,0,0,0,0,0,0,nullptr);
}
void replace(HWND h,HFONT& current,HFONT next,HFONT fallback) {
    if(h && IsWindow(h)) {
        SendMessage(h,WM_SETFONT,WPARAM(next?next:fallback),0);
        InvalidateRect(h,nullptr,TRUE);
    }
    if(current)DeleteObject(current);
    current=next;
}
// SWELL measures the row from the control font before sending NM_CUSTOMDRAW.
// Use a separate font for that measurement, then select the text font for cells.
HFONT rowFont(int target) {
    // Positive heights request the full line box instead of the em size.
    int px=target-4;
    auto best=makeFont(px);
    int error=std::abs(int(metrics(best).tmHeight)-px);
    for(int delta:{-1,1,-2,2}) {
        if(!error)break;
        auto f=makeFont(px+delta);
        int diff=std::abs(int(metrics(f).tmHeight)-px);
        if(diff<error){std::swap(f,best);error=diff;}
        DeleteObject(f);
    }
    return best;
}
// SWELL draws the triangle in a gutter derived from the row font. Keep
// the native label, selection and theme, resizing only that triangle.
HTREEITEM itemAt(int y) {
    TVHITTESTINFO hit{};
    hit.pt={1,y};
    return TreeView_HitTest(tree,&hit);
}
int itemLeft(HTREEITEM item) {
    int left=0;
    while((item=TreeView_GetParent(tree,item)))left+=rowHeight;
    return left;
}
void arrows(int native) {
    RECT r{};
    GetClientRect(tree,&r);
    auto first=itemAt(0);
    if(!first || r.right<1 || r.bottom<1)return;
    // A partially scrolled first row still counts as a full row in SWELL.
    int y=0;
    while(y<rowHeight && itemAt(y)==first)++y;
    y-=rowHeight;
    const int right=r.right-1-(itemAt(r.bottom-1)?GetSystemMetrics(SM_CXVSCROLL):0);
    if(right<=0)return;
    PAINTSTRUCT paint{};
    auto dc=BeginPaint(tree,&paint);
    if(!dc)return;
    auto copy=SWELL_CreateMemContext(nullptr,right,rowHeight);
    if(copy) {
        for(;y<r.bottom;y+=rowHeight) {
            TVITEM v{};
            v.mask=TVIF_HANDLE|TVIF_CHILDREN;
            v.hItem=itemAt(std::max(y,0));
            if(!v.hItem)break;
            if(!TreeView_GetItem(tree,&v))continue;
            int x=itemLeft(v.hItem)+1;
            int width=right-x;
            if(width<=std::max(native,arrowSize)+2)continue;
            BitBlt(copy,0,0,width,rowHeight,dc,x,y,SRCCOPY);
            if(arrowSize>native) {
                BitBlt(dc,x+arrowSize+2,y,width-arrowSize-2,rowHeight,copy,native+2,0,SRCCOPY);
            }
            // The last column before the label is always empty.
            StretchBlt(dc,x,y,std::max(native,arrowSize)+2,rowHeight,copy,native+1,0,1,rowHeight,SRCCOPY);
            if(v.cChildren) {
                int top=(rowHeight-arrowSize)/2;
                StretchBlt(dc,x,y+top,arrowSize,arrowSize,copy,0,rowHeight/4,native,native,SRCCOPY);
            }
        }
        SWELL_DeleteGfxContext(copy);
    }
    EndPaint(tree,&paint);
}
LRESULT sidebarProc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    int native=rowHeight/4*2;
    bool adjust=h==tree && native && arrowSize && native!=arrowSize;
    if(adjust && msg==WM_LBUTTONDOWN) {
        int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
        if(auto item=itemAt(y)) {
            int left=itemLeft(item);
            if(x>=left+native+3 && x<left+arrowSize+3)l=MAKELPARAM(left+native,y);
            else if(x>=left+arrowSize+3 && x<left+native+3)l=MAKELPARAM(left+native+3,y);
        }
    }
    auto result=treeProc(h,msg,w,l);
    if(adjust && msg==WM_PAINT && h==tree)arrows(native);
    return result;
}
}
HFONT paintFont() {return layout?(text?text:original):nullptr;}
void apply(const Values& v) {
    if(!list || v==active)return;
    if(v[0]!=active[0] || v[1]!=active[1]) {
        auto font=v[1]?makeFont(-scale(v[1])):nullptr;
        auto normal=font?font:original;
        int height=std::max(scale(v[0]?v[0]:defaults[0]),int(metrics(normal).tmHeight)+(v[0]?0:4));
        auto measure=(v[0] || v[1])?rowFont(height):nullptr;
        replace(list,layout,measure,original);
        if(text)DeleteObject(text);
        text=font;
    }
    if(v[2]!=active[2] || v[3]!=active[3]) {
        if(v[2]!=active[2])replace(tree,side,v[2]?makeFont(-scale(v[2])):nullptr,sideOriginal);
        rowHeight=metrics(side?side:sideOriginal).tmHeight;
        // The largest glyph also fits a row at the smallest supported font.
        arrowSize=v[3]?scale(4)+(scale(v[3])+1)/3:metrics(sideOriginal).tmHeight/4*2;
        if(tree && IsWindow(tree))InvalidateRect(tree,nullptr,TRUE);
    }
    active=v;
}
void attach(HWND e,HWND view) {
    list=view;tree=GetDlgItem(e,1000);
    original=HFONT(SendMessage(list,WM_GETFONT,0,0));
    sideOriginal=HFONT(SendMessage(tree,WM_GETFONT,0,0));
    auto a=metrics(original),b=metrics(sideOriginal);
    defaults={logical(a.tmHeight+4),logical(a.tmHeight-a.tmInternalLeading),
              logical(b.tmHeight-b.tmInternalLeading),12};
    treeProc=tree?(WNDPROC)GetWindowLong(tree,GWL_WNDPROC):nullptr;
    if(treeProc)SetWindowLong(tree,GWL_WNDPROC,LONG_PTR(sidebarProc));
    apply(saved);
}
void detach() {
    if(tree && IsWindow(tree) && GetWindowLong(tree,GWL_WNDPROC)==LONG_PTR(sidebarProc))
        SetWindowLong(tree,GWL_WNDPROC,LONG_PTR(treeProc));
    apply({});
    list=tree=nullptr;
    original=sideOriginal=nullptr;
}
}
