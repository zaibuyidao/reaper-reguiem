#include "sizes.hpp"

namespace media::sizes {
namespace {
HWND list{},tree{};
HFONT original{},sideOriginal{},layout{},text{},side{};
Values active{};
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
    if(v[2]!=active[2])replace(tree,side,v[2]?makeFont(-scale(v[2])):nullptr,sideOriginal);
    active=v;
}
void attach(HWND e,HWND view) {
    list=view;tree=GetDlgItem(e,1000);
    original=HFONT(SendMessage(list,WM_GETFONT,0,0));
    sideOriginal=HFONT(SendMessage(tree,WM_GETFONT,0,0));
    auto a=metrics(original),b=metrics(sideOriginal);
    defaults={logical(a.tmHeight+4),logical(a.tmHeight-a.tmInternalLeading),
              logical(b.tmHeight-b.tmInternalLeading)};
    apply(saved);
}
void detach() {
    apply({});
    list=tree=nullptr;
    original=sideOriginal=nullptr;
}
}
