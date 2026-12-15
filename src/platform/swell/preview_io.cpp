#include "preview_io.hpp"
#include "preview_range.hpp"
#include <cmath>
#include <cstring>

namespace audition {
namespace {
BOOL (*scrollInfo)(HWND,int,LPSCROLLINFO);
int (*scrollPos)(HWND,int,int,BOOL);
thread_local HWND forwarding{};
}
void configureScroll(void* (*fn)(const char*)) {
    scrollInfo=reinterpret_cast<decltype(scrollInfo)>(fn("CoolSB_GetScrollInfo"));
    scrollPos=reinterpret_cast<decltype(scrollPos)>(fn("CoolSB_SetScrollPos"));
}
bool valid(HWND h) {
    return h && GetDlgItem(h,1001) && GetDlgItem(h,1046) && GetDlgItem(h,1016) &&
        GetDlgItem(h,1002) && GetDlgItem(h,1009);
}
bool previewLayout(HWND h, HWND wave, PreviewLayout& v) {
    if(!wave || wave!=GetDlgItem(h,1046) ) return false;
    GetClientRect(wave,&v.client);
    if(v.client.right<3 || v.client.right>32767 || v.client.bottom<3) return false;
    static const auto range=locatePreviewRange();
    if(range.begin && range.end) {
        double begin,end;
        std::memcpy(&begin,range.begin,sizeof(begin));
        std::memcpy(&end,range.end,sizeof(end));
        if(v.setRange(begin,end)) return true;
    }
    // Fall back to the public bar on unrecognized Explorer builds.
    auto& sc=v.scroll;
    if(!scrollInfo || !scrollInfo(wave,SB_HORZ,&sc) || !sc.nPage || sc.nMax<=sc.nMin ||
       sc.nPos<sc.nMin || sc.nPos>sc.nMax) return false;
    const double extent=double(sc.nMax)-sc.nMin;
    v.width=sc.nPage/extent;
    v.origin=(sc.nPos-sc.nMin)/extent;
    return v.width>0 && v.width<=1+1/extent;
}
void panPreview(HWND wave,int pan) {
    if(scrollPos) scrollPos(wave,SB_HORZ,pan,TRUE);
    SendMessage(wave,WM_HSCROLL,MAKEWPARAM(SB_THUMBPOSITION,pan),0);
}
std::wstring clockLabel(HWND h) {
    char label[192]{};
    GetDlgItemText(h,1016,label,sizeof(label));
    return decode(label);
}
void selectRow(HWND list,int row) {
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
}
bool forwardingClick(HWND wave){return forwarding==wave;}
void previewClick(HWND wave,LPARAM where) {
    auto previous=forwarding;
    HWND focus=GetFocus();
    forwarding=wave;
    SendMessage(wave,WM_LBUTTONDOWN,MK_LBUTTON,where);
    SendMessage(wave,WM_LBUTTONUP,0,where);
    forwarding=previous;
    if(focus && focus!=wave && GetFocus()==wave && IsWindow(focus)) SetFocus(focus);
}
}
