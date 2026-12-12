#include "views.hpp"
namespace media {
namespace {
HWND list{},wave{};
WNDPROC base{};
bool held{};
void draw(HWND h,bool preview) {
    auto d=drawing(preview);
    if(d.blocks.empty() && d.cells.empty())return;
    PAINTSTRUCT ps{};
    auto dc=BeginPaint(h,&ps);
    if(!dc)return;
    RECT bounds{};GetClientRect(h,&bounds);
    for(auto& block:d.blocks) {
        bool active=d.selected && d.selected->begin==block.span.begin;
        RECT rect{block.left,1,block.right,d.height};
        auto brush=CreateSolidBrushAlpha(RGB(40,135,216),active?.45f:.20f);
        FillRect(dc,&rect,brush);DeleteObject(brush);
    }
    int header=preview?0:SWELL_GetListViewHeaderHeight(h);
    for(auto& cell:d.cells) {
        auto r=cell.rect;
        if(!cell.data || r.bottom<=header || r.top>=bounds.bottom || r.right<=0)continue;
        auto pen=CreatePen(0,1,cell.color);
        auto old=SelectObject(dc,pen);
        for(int x=std::max(0,int(r.left));x<std::min(int(r.right),int(bounds.right));x++){
            auto [a,b]=requiem::amplitude(cell.data,x-r.left,r.right-r.left,r.bottom-r.top);
            if(r.top+b<header)continue;
            MoveToEx(dc,x,std::max(header,int(r.top+a)),nullptr);
            LineTo(dc,x,r.top+b+1);
        }
        SelectObject(dc,old);DeleteObject(pen);
        if(cell.cursor>=0){
            pen=CreatePen(0,1,d.playColor);old=SelectObject(dc,pen);
            MoveToEx(dc,cell.cursor,std::max(header,int(r.top)),nullptr);LineTo(dc,cell.cursor,r.bottom);
            SelectObject(dc,old);DeleteObject(pen);
        }
    }
    EndPaint(h,&ps);
}
LRESULT table(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto next=base;
    if(msg==WM_LBUTTONUP && held){held=false;return 0;}
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
        held=clickRow(GET_X_LPARAM(l),GET_Y_LPARAM(l),msg==WM_LBUTTONDBLCLK);
        if(held)return 0;
    }
    auto result=next(h,msg,w,l);
    if(msg==WM_PAINT && list==h)draw(h,false);
    return result;
}
}
void installViews(HWND view,HWND preview) {
    list=view;wave=preview;
    base=(WNDPROC)GetWindowLong(list,GWL_WNDPROC);
    if(base)SetWindowLong(list,GWL_WNDPROC,LONG_PTR(table));
}
void removeViews() {
    if(list && IsWindow(list) && GetWindowLong(list,GWL_WNDPROC)==LONG_PTR(table))
        SetWindowLong(list,GWL_WNDPROC,LONG_PTR(base));
    list=wave=nullptr;held=false;
}
void repaint(bool rows,bool preview) {
    if(rows && list)InvalidateRect(list,nullptr,FALSE);
    if(preview && wave)InvalidateRect(wave,nullptr,FALSE);
}
void painted(HWND h){draw(h,true);}
void editsChanged(HWND){}
void columnOrder(std::vector<int>& order,int pos){
    int n=int(order.size())-1;
    std::move_backward(order.begin()+pos,order.end()-1,order.end());
    order[pos]=n;
}
int columnPosition(const std::vector<int>& order,int col){
    return int(std::find(order.begin(),order.end(),col)-order.begin());
}
}
