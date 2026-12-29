#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#endif
#include "saved_searches.hpp"
#include "silence.hpp"
#include <algorithm>
#include <cstdlib>

namespace media::saved_searches {
namespace {
constexpr int panelId=0x7320,none=-1,saveButton=-2,scrollTrack=-3;
struct Panel {
    HWND window{};
    int bar=22,first{},hot=none,pressed=none,anchor{},drop=none;
    bool dragging{},menu{};
} view;

struct Layout {
    int width,height,header,pitch,page,limit,right;
    RECT thumb{};
    Layout(){
        RECT r{};
        GetClientRect(view.window,&r);
        width=r.right;height=r.bottom;
        header=view.bar+std::max(4,view.bar/4);
        pitch=2*view.bar;
        int space=std::max(1,height-header);
        page=std::max(1,space/pitch);
        limit=std::max(0,count()-page);
        view.first=std::clamp(view.first,0,limit);
        right=width;
        if(limit){
            right-=std::max(7,view.bar/3);
            int size=std::min(space,std::max(view.bar,space*page/count()));
            int y=header+int(double(space-size)*view.first/limit);
            thumb={right+1,y,width-1,y+size};
        }
    }
    int hit(int x,int y) const {
        if(x<0 || x>=width || y<0 || y>=height)return none;
        if(y<header)return saveButton;
        if(x>=right)return scrollTrack;
        int i=view.first+(y-header)/pitch;
        return i<count()?i:none;
    }
    bool hasMenu() const {return right>view.bar*4;}
    bool menuAt(int x) const {return hasMenu() && x>=right-view.bar;}
};
void redraw(){if(view.window)InvalidateRect(view.window,nullptr,FALSE);}
void hover(int item){
    if(item==view.hot)return;
    view.hot=item;
    if(item!=none || view.dragging)SetTimer(view.window,1,100,nullptr);
    else KillTimer(view.window,1);
    redraw();
}
void cancel(){
    view.pressed=view.drop=none;
    view.dragging=view.menu=false;
    hover(none);
    if(GetCapture()==view.window)ReleaseCapture();
    redraw();
}
void scroll(const Layout& m,int first){
    first=std::clamp(first,0,m.limit);
    if(first==view.first)return;
    view.first=first;
    redraw();
}
void drag(const Layout& m,int x,int y){
    if(view.pressed==scrollTrack){
        int travel=m.height-m.header-(m.thumb.bottom-m.thumb.top);
        if(travel>0)scroll(m,int(double(y-view.anchor-m.header)*m.limit/travel+.5));
        return;
    }
    if(view.pressed<0 || view.menu || count()<2)return;
    if(!view.dragging && std::abs(y-view.anchor)<std::max(4,view.bar/5))return;
    view.dragging=true;
    int target=none;
    if(x>=-view.bar && x<m.width+view.bar && y>=0 && y<m.height+view.bar){
        target=std::min(count()-1,view.first+std::max(0,y-m.header)/m.pitch);
    }
    if(view.drop!=target){view.drop=target;redraw();}
}
void tick(){
    POINT p{};
    GetCursorPos(&p);
    if(view.dragging && GetCapture()==view.window){
        ScreenToClient(view.window,&p);
        Layout m;
        if(p.x>=0 && p.x<m.width && p.y>=0 && p.y<m.height+view.bar){
            if(p.y<m.header+view.bar/3)scroll(m,view.first-1);
            else if(p.y>=m.height-view.bar/3)scroll(m,view.first+1);
        }
        drag(m,p.x,p.y);
    }else if(view.pressed==none && WindowFromPoint(p)!=view.window)hover(none);
}
void popup(int index,POINT p){
    if(index<0 || index>=count())return;
    HMENU menu=CreatePopupMenu();
    if(!menu)return;
#ifdef _WIN32
    AppendMenuW(menu,MF_STRING,1,L"Rename...");
    AppendMenuW(menu,MF_STRING,2,L"Delete");
#else
    InsertMenu(menu,0,MF_BYPOSITION|MF_STRING,1,"Rename...");
    InsertMenu(menu,1,MF_BYPOSITION|MF_STRING,2,"Delete");
#endif
    auto h=view.window;
    ClientToScreen(h,&p);
    int action=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,h,nullptr);
    DestroyMenu(menu);
    if(h!=view.window || index>=count())return;
    if(action==1)rename(index);
    if(action==2)remove(index);
}

void fill(HDC dc,RECT r,int color){
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
}
void drawLabel(HDC dc,RECT r,const std::wstring& value,int ink){
    if(value.empty() || r.right<=r.left)return;
    SetTextColor(dc,ink);
    constexpr int flags=DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS;
#ifdef _WIN32
    DrawTextW(dc,value.c_str(),-1,&r,flags);
#else
    DrawText(dc,silence::utf8(value).c_str(),-1,&r,flags);
#endif
}
void paint(HDC dc){
    Layout m;
    int bg=GetSysColor(COLOR_WINDOW),fg=GetSysColor(COLOR_BTNTEXT);
#ifdef _WIN32
    int saved=SaveDC(dc);
    auto tree=GetDlgItem(GetParent(GetParent(view.window)),1000);
    auto paper=TreeView_GetBkColor(tree),ink=TreeView_GetTextColor(tree);
    if(paper!=CLR_NONE)bg=paper;
    if(ink!=CLR_NONE)fg=ink;
    auto font=SendMessage(tree,WM_GETFONT,0,0);
    SelectObject(dc,font?HFONT(font):GetStockObject(DEFAULT_GUI_FONT));
#endif
    auto mix=[&](int weight){
        auto channel=[weight](int a,int b){return (a*(100-weight)+b*weight)/100;};
        return RGB(channel(GetRValue(bg),GetRValue(fg)),channel(GetGValue(bg),GetGValue(fg)),
                   channel(GetBValue(bg),GetBValue(fg)));
    };
    SetBkMode(dc,TRANSPARENT);
    int b=view.bar,mid=m.header/2,d=std::max(4,b/4);
    fill(dc,{0,0,m.width,m.height},bg);
    fill(dc,{0,0,m.width,m.header-1},mix(view.pressed==saveButton?26:view.hot==saveButton?21:14));
    fill(dc,{mid-d,mid,mid+d+1,mid+1},fg);
    fill(dc,{mid,mid-d,mid+1,mid+d+1},fg);
    drawLabel(dc,{m.header,0,m.width-4,m.header},L"SAVE CURRENT SEARCH",fg);
    bool grip=count()>1 && m.right>5*b;
    int start=grip?b:b/2,end=m.right-(m.hasMenu()?b:b/2);
    int selected=current(),total=count();
    for(int i=view.first;i<total;++i){
        int top=m.header+(i-view.first)*m.pitch;
        if(top>=m.height)break;
        int bottom=top+m.pitch,y=top+b;
        bool down=view.pressed==i,hot=view.hot==i && !view.dragging,active=selected==i;
        if(active || down || hot)
            fill(dc,{0,top,m.right,bottom},mix(down?23:active?16:8));
        if(active)fill(dc,{0,top+3,2,bottom-3},mix(85));
        if(grip){
            int c=mix(hot || down?70:35);
            for(int x:{b/2-2,b/2+2})for(int v:{y-5,y-1,y+3})fill(dc,{x,v,x+2,v+2},c);
        }
        auto subtitle=detail(i);
        drawLabel(dc,{start,top+2,end,subtitle.empty()?bottom-2:y+1},title(i),fg);
        drawLabel(dc,{start,y-1,end,bottom-2},subtitle,mix(70));
        if((hot || active) && m.hasMenu()){
            int x=m.right-b/2;
            for(int u:{x-5,x-1,x+3})fill(dc,{u,y-1,u+2,y+1},mix(78));
        }
        fill(dc,{start,bottom-1,m.right-b/3,bottom},mix(10));
    }
    if(m.limit)fill(dc,m.thumb,mix(view.pressed==scrollTrack?65:38));
    if(view.drop>=0 && view.drop!=view.pressed){
        int gap=view.drop+(view.drop>view.pressed);
        int y=std::min(m.height-2,m.header+(gap-view.first)*m.pitch);
        fill(dc,{0,y,m.right,y+2},fg);
    }
#ifdef _WIN32
    if(saved)RestoreDC(dc,saved);
#endif
}
#ifdef _WIN32
void paintBuffered(HDC dc){
    RECT r{};
    GetClientRect(view.window,&r);
    auto buffer=CreateCompatibleDC(dc);
    auto bitmap=buffer?CreateCompatibleBitmap(dc,r.right,r.bottom):nullptr;
    auto previous=bitmap?SelectObject(buffer,bitmap):nullptr;
    if(previous){
        paint(buffer);
        BitBlt(dc,0,0,r.right,r.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,previous);
    }else paint(dc);
    if(bitmap)DeleteObject(bitmap);
    if(buffer)DeleteDC(buffer);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){paint(HDC(w));return 0;}
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
    switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            auto dc=BeginPaint(h,&ps);
#ifdef _WIN32
            if(dc)paintBuffered(dc);
#else
            if(dc && h==view.window)paint(dc);
#endif
            EndPaint(h,&ps);
            return 0;
        }
        case WM_TIMER:if(w==1)tick();return 0;
        case WM_MOUSEWHEEL:{
            Layout m;
            if(view.pressed==none){
                hover(none);
                scroll(m,view.first+(short(HIWORD(w))>0?-1:1));
            }
            return 0;
        }
        case WM_MOUSEMOVE:{
            Layout m;
            if(view.pressed!=none)drag(m,x,y);
            else hover(m.hit(x,y));
            return 0;
        }
        case WM_SETCURSOR:{
            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(h,&p);
            int i=Layout{}.hit(p.x,p.y);
            SetCursor(LoadCursor(nullptr,view.dragging?IDC_SIZENS:i>=0 || i==saveButton?IDC_HAND:IDC_ARROW));
            return TRUE;
        }
        case WM_LBUTTONDOWN:{
            Layout m;
            int i=m.hit(x,y);
            if(i==none)return 0;
            if(i==scrollTrack && (y<m.thumb.top || y>=m.thumb.bottom)){
                scroll(m,view.first+(y<m.thumb.top?-m.page:m.page));
                return 0;
            }
            hover(i);
            view.pressed=i;
            view.menu=i>=0 && m.menuAt(x);
            view.anchor=i==scrollTrack?y-m.thumb.top:y;
            SetCapture(h);
            redraw();
            return 0;
        }
        case WM_LBUTTONDBLCLK:return 0;
        case WM_CAPTURECHANGED:if(view.pressed!=none)cancel();return 0;
        case WM_LBUTTONUP:{
            int i=view.pressed;
            Layout m;
            if(i>=0)drag(m,x,y);
            bool dragging=view.dragging,menu=view.menu;
            int drop=view.drop;
            cancel();
            if(dragging){
                if(drop>=0 && drop!=i)move(i,drop);
            }else if(i==m.hit(x,y)){
                if(i==saveButton)add();
                else if(i>=0 && menu && m.menuAt(x))popup(i,{x,y});
                else if(i>=0 && !menu && !m.menuAt(x))recall(i);
            }
            return 0;
        }
        case WM_RBUTTONUP:
            if(view.pressed==none)popup(Layout{}.hit(x,y),{x,y});
            return 0;
        case WM_CONTEXTMENU:return 0;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
}
void layout(HWND parent,bool visible,int width,int height,int bar){
    if(!visible){
        if(view.window){cancel();ShowWindow(view.window,SW_HIDE);}
        return;
    }
    if(!view.window){
#ifdef _WIN32
        auto h=CreateWindowExW(0,L"Static",L"Save Searches",WS_CHILD|SS_NOTIFY|WS_CLIPSIBLINGS,
            0,0,0,0,parent,HMENU(INT_PTR(panelId)),nullptr,nullptr);
        if(!h)return;
        if(!SetWindowSubclass(h,proc,1,0)){DestroyWindow(h);return;}
        view.window=h;
#else
        view.window=SWELL_CreateDialog(nullptr,nullptr,parent,(DLGPROC)proc,0);
        if(!view.window)return;
        SetWindowLong(view.window,GWL_ID,panelId);
#endif
    }
    view.bar=std::max(1,bar);
    SetWindowPos(view.window,HWND_TOP,1,1,std::max(1,width),std::max(1,height),SWP_NOACTIVATE);
    ShowWindow(view.window,SW_SHOWNA);
    refresh();
}
void refresh(){
    if(!view.window)return;
    Layout m;
    int i=current();
    if(i>=0)scroll(m,std::clamp(view.first,i-m.page+1,i));
    redraw();
}
void detach(){
    if(view.window && IsWindow(view.window)){
        cancel();
        KillTimer(view.window,1);
        DestroyWindow(view.window);
    }
    view={};
}
}
