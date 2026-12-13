#include "sizes.hpp"
#include "sidebar.hpp"

namespace media::sizes {
namespace {
HWND list{},tree{},ucsTree{};
HFONT original{},sideOriginal{},layout{},text{},side{};
Values active{};
WNDPROC treeProc{},ucsProc{};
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
HTREEITEM itemAt(HWND h,int y) {
    TVHITTESTINFO hit{};
    hit.pt={1,y};
    return TreeView_HitTest(h,&hit);
}
int itemLeft(HWND h,HTREEITEM item) {
    int left=0;
    while((item=TreeView_GetParent(h,item)))left+=rowHeight;
    return left;
}
void drawSecondaryText(HDC dc,HDC copy,HTREEITEM item,int y,int left,int right,int native){
    const char* leftText{};
    auto text=media::sidebar::secondaryText(item,leftText);
    if(!text)return;
    int gap=std::max(4,rowHeight/3);
    int available=right-left-2*gap;
    if(available<3*gap)return;
    auto old=SelectObject(dc,side?side:sideOriginal);
    RECT size{},primary{};
    DrawText(dc,leftText,-1,&primary,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
    DrawText(dc,text,-1,&size,DT_CALCRECT|DT_SINGLELINE|DT_NOPREFIX);
    int width=std::min(std::max(available/2,available-int(primary.right)-2),int(size.right)+2);
    RECT rect{right-gap-width,y,right-gap,y+rowHeight};
    // The source pixel immediately before the native text carries the
    // theme's background, including selection and focus.
    StretchBlt(dc,rect.left-gap,y,width+2*gap,rowHeight,copy,native+1,0,1,rowHeight,SRCCOPY);
    int fg=GetSysColor(COLOR_BTNTEXT),bg=GetSysColor(COLOR_3DFACE);
    SetBkMode(dc,TRANSPARENT);
    if(primary.right>available-width){
        RECT first{left,y,rect.left-gap,y+rowHeight};
        StretchBlt(dc,left,y,first.right-left,rowHeight,copy,native+1,0,1,rowHeight,SRCCOPY);
        SetTextColor(dc,fg);
        DrawText(dc,leftText,-1,&first,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    }
    auto blend=[](int a,int b){return (a*7+b*3)/10;};
    SetTextColor(dc,RGB(blend(GetRValue(fg),GetRValue(bg)),blend(GetGValue(fg),GetGValue(bg)),
                        blend(GetBValue(fg),GetBValue(bg))));
    DrawText(dc,text,-1,&rect,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    SelectObject(dc,old);
}
void arrows(HWND h,int native) {
    RECT r{};
    GetClientRect(h,&r);
    auto first=itemAt(h,0);
    if(!first || r.right<1 || r.bottom<1)return;
    // A partially scrolled first row still counts as a full row in SWELL.
    int y=0;
    while(y<rowHeight && itemAt(h,y)==first)++y;
    y-=rowHeight;
    const int right=r.right-1-(itemAt(h,r.bottom-1)?GetSystemMetrics(SM_CXVSCROLL):0);
    if(right<=0)return;
    PAINTSTRUCT paint{};
    auto dc=BeginPaint(h,&paint);
    if(!dc)return;
    auto copy=SWELL_CreateMemContext(nullptr,right,rowHeight);
    if(copy) {
        for(;y<r.bottom;y+=rowHeight) {
            TVITEM v{};
            v.mask=TVIF_HANDLE|TVIF_CHILDREN;
            v.hItem=itemAt(h,std::max(y,0));
            if(!v.hItem)break;
            if(!TreeView_GetItem(h,&v))continue;
            int x=itemLeft(h,v.hItem)+1;
            int width=right-x;
            // Linux SWELL has a fixed one-row indent per level. Align
            // leaves with the root text without moving the disclosure.
            int label=std::max(native,arrowSize)+2;
            if(width<=label)continue;
            BitBlt(copy,0,0,width,rowHeight,dc,x,y,SRCCOPY);
            if(h==ucsTree && !v.cChildren && x>1){
                StretchBlt(dc,1,y,right-1,rowHeight,copy,native+1,0,1,rowHeight,SRCCOPY);
                BitBlt(dc,1+label,y,width-native-2,rowHeight,copy,native+2,0,SRCCOPY);
                drawSecondaryText(dc,copy,v.hItem,y,1+label,right,native);
                continue;
            }
            if(label>native+2)
                BitBlt(dc,x+label,y,width-label,rowHeight,copy,native+2,0,SRCCOPY);
            // The last column before the label is always empty.
            StretchBlt(dc,x,y,label,rowHeight,copy,native+1,0,1,rowHeight,SRCCOPY);
            if(h==ucsTree)drawSecondaryText(dc,copy,v.hItem,y,x+label,right,native);
            if(v.cChildren) {
                int top=(rowHeight-arrowSize)/2;
                StretchBlt(dc,x,y+top,arrowSize,arrowSize,copy,0,rowHeight/4,native,native,SRCCOPY);
            }
        }
        SWELL_DeleteGfxContext(copy);
    }
    EndPaint(h,&paint);
}
LRESULT sidebarProc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    int native=rowHeight/4*2;
    auto next=h==ucsTree?ucsProc:treeProc;
    bool adjust=native && arrowSize && (native!=arrowSize || h==ucsTree);
    if(adjust && msg==WM_LBUTTONDOWN) {
        int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
        if(auto item=itemAt(h,y)) {
            int left=itemLeft(h,item);
            if(x>=left+native+3 && x<left+arrowSize+3)l=MAKELPARAM(left+native,y);
            else if(x>=left+arrowSize+3 && x<left+native+3)l=MAKELPARAM(left+native+3,y);
        }
    }
    auto result=next(h,msg,w,l);
    if(adjust && msg==WM_PAINT)arrows(h,native);
    return result;
}
void syncUcs(){
    if(!ucsTree || !IsWindow(ucsTree))return;
    SendMessage(ucsTree,WM_SETFONT,WPARAM(side?side:sideOriginal),0);
    InvalidateRect(ucsTree,nullptr,TRUE);
}
}
void setUcsTree(HWND h){
    if(ucsTree && IsWindow(ucsTree) && GetWindowLong(ucsTree,GWL_WNDPROC)==LONG_PTR(sidebarProc))
        SetWindowLong(ucsTree,GWL_WNDPROC,LONG_PTR(ucsProc));
    ucsTree=h;
    ucsProc=h?(WNDPROC)GetWindowLong(h,GWL_WNDPROC):nullptr;
    if(ucsProc)SetWindowLong(h,GWL_WNDPROC,LONG_PTR(sidebarProc));
    syncUcs();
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
        syncUcs();
    }
    active=v;
}
void attach(HWND e,HWND view) {
    list=view;tree=GetDlgItem(e,1000);
    original=HFONT(SendMessage(list,WM_GETFONT,0,0));
    sideOriginal=HFONT(SendMessage(tree,WM_GETFONT,0,0));
    auto a=metrics(original),b=metrics(sideOriginal);
    rowHeight=b.tmHeight;
    arrowSize=rowHeight/4*2;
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
