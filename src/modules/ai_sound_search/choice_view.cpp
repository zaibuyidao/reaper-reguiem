#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#endif
#include "choice_view.hpp"
#include "preview_io.hpp"
#include <chrono>
#include <cstdlib>

namespace media::sound_search::chips {
namespace {
using Clock=std::chrono::steady_clock;
HWND view{};
int pitch{},topInset{},hot=-1,pressed=-1;
bool tip{},keyboard{};
Clock::time_point entered{};
void (*notify)(){};
void (*menu)(){};
// Use the same Windows scrollbar as the Explorer sidebars. On SWELL,
// REAPER provides the scroll range and thumb through CoolSB.
struct ScrollBar {
    int lines=-1,page{},position{};
#ifndef _WIN32
    int (*uninit)(HWND){};
    int (*set)(HWND,int,LPSCROLLINFO,BOOL){};
    BOOL (*show)(HWND,int,BOOL){};
    bool themed{};
    void attach(){
        using Init=BOOL(*)(HWND);
        auto init=reinterpret_cast<Init>(hostFunction("InitializeCoolSB"));
        uninit=reinterpret_cast<decltype(uninit)>(hostFunction("UninitializeCoolSB"));
        set=reinterpret_cast<decltype(set)>(hostFunction("CoolSB_SetScrollInfo"));
        show=reinterpret_cast<decltype(show)>(hostFunction("CoolSB_ShowScrollBar"));
        themed=init && uninit && set && show && init(view);
    }
#endif
    void sync(){
        bool overflow=choices.lines>choices.pageSize;
        bool resized=choices.lines!=lines || choices.pageSize!=page;
        if(!resized && choices.first==position)return;
        lines=choices.lines;
        page=choices.pageSize;
        position=choices.first;
        SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS};
        if(!resized)si.fMask=SIF_POS;
        si.nMax=std::max(0,choices.lines-1);
        si.nPage=choices.pageSize;
        si.nPos=choices.first;
#ifdef _WIN32
        SetScrollInfo(view,SB_VERT,&si,TRUE);
        if(resized)ShowScrollBar(view,SB_VERT,overflow);
#else
        if(themed){
            set(view,SB_VERT,&si,TRUE);
            if(resized)show(view,SB_VERT,overflow);
        }
#endif
    }
} bar;
void hover(int index){
    if(index==hot)return;
    if(tip && tooltip)tooltip("",0,0,false);
    tip=false;
    hot=index;
    if(hot>=0){
        entered=Clock::now();
        SetTimer(view,2,100,nullptr);
    }else KillTimer(view,2);
    InvalidateRect(view,nullptr,FALSE);
}
void tipTick(){
    POINT p{};
    GetCursorPos(&p);
    if(WindowFromPoint(p)!=view){hover(-1);return;}
    if(!tip && tooltip && hot>=0 && hot<int(choices.items.size()) &&
       Clock::now()-entered>std::chrono::milliseconds(450)){
        const auto& item=choices.items[hot].value;
        auto text=item.group+"  /  "+item.keywords;
        if(!item.ucs.empty())text+="\nUCS: "+item.ucs;
        tooltip(text.c_str(),p.x+12,p.y+16,true);
        tip=true;
    }
}
void text(HDC dc,const std::string& s,RECT& r,int flags){
    flags|=DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX;
#ifdef _WIN32
    DrawTextW(dc,audition::decode(s.c_str()).c_str(),-1,&r,flags);
#else
    DrawText(dc,s.c_str(),-1,&r,flags);
#endif
}
RECT bounds(const ::sound_search::Choice& item){
    int y=topInset+(item.line-choices.first)*pitch;
    int pad=choices.inset(pitch);
    return {item.x,y+pad,item.x+item.width,y+pitch-pad};
}
int hit(int x,int y){
    RECT r{};GetClientRect(view,&r);
    if(x<0 || x>=r.right || y<0 || y>=r.bottom)return -1;
    for(int i=0;i<int(choices.items.size());++i){
        auto box=bounds(choices.items[i]);
        if(x>=box.left && x<box.right && y>=box.top && y<box.bottom)return i;
    }
    return -1;
}
void drawChoices(HDC dc,const RECT& area){
    auto bg=background(),fg=foreground();
    auto fill=CreateSolidBrush(bg);
    FillRect(dc,&area,fill);
    DeleteObject(fill);
#ifdef _WIN32
    auto saved=SaveDC(dc);
    SelectObject(dc,HFONT(SendMessage(GetParent(view),WM_GETFONT,0,0)));
#endif
    SetBkMode(dc,TRANSPARENT);
    std::string group;
    for(int i=0;i<int(choices.items.size());++i){
        const auto& item=choices.items[i];
        auto r=bounds(item);
        if(r.top<0 || r.bottom>area.bottom || item.line>=choices.first+choices.pageSize)continue;
        if(group!=item.value.group){
            group=item.value.group;
            RECT label{0,r.top,r.left-pitch/4,r.bottom};
            SetTextColor(dc,mix(fg,bg,29));
            text(dc,group,label,DT_LEFT|DT_END_ELLIPSIS);
        }
        bool focus=keyboard && GetFocus()==view && i==choices.cursor;
        pill(dc,r,item.selected,i==hot,focus);
        r.left+=pitch/4;r.right-=pitch/4;
        text(dc,item.value.keywords,r,DT_CENTER|DT_END_ELLIPSIS);
    }
#ifdef _WIN32
    if(saved)RestoreDC(dc,saved);
#endif
}
void paint(HDC dc){
    RECT area{};GetClientRect(view,&area);
#ifdef _WIN32
    // Present the labels, rounded fills and text in a single update.
    auto buffer=CreateCompatibleDC(dc);
    auto bitmap=buffer?CreateCompatibleBitmap(dc,area.right,area.bottom):nullptr;
    auto old=bitmap?SelectObject(buffer,bitmap):nullptr;
    if(old){
        drawChoices(buffer,area);
        BitBlt(dc,0,0,area.right,area.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,old);
    }else drawChoices(dc,area);
    if(bitmap)DeleteObject(bitmap);
    if(buffer)DeleteDC(buffer);
#else
    drawChoices(dc,area);
#endif
}
void scroll(int step){
    hover(-1);
    int before=choices.first;
    choices.scroll(step);
    if(before==choices.first)return;
    bar.sync();
    InvalidateRect(view,nullptr,FALSE);
}
void toggle(int i){
    if(i<0)return;
    choices.toggle(i);
    bar.sync();
    InvalidateRect(view,nullptr,FALSE);
    notify();
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){paint(HDC(w));return 0;}
    if(msg==WM_GETDLGCODE)return DLGC_WANTARROWS|DLGC_WANTCHARS;
    // SS_NOTIFY would otherwise treat the non-client bar as part of a tag.
    if(msg==WM_NCHITTEST || msg==WM_NCLBUTTONDOWN)
        return DefWindowProcW(h,msg,w,l);
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    switch(msg){
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            auto dc=BeginPaint(h,&ps);
            if(dc)paint(dc);
            EndPaint(h,&ps);return 0;
        }
        case WM_SETFOCUS:case WM_KILLFOCUS:InvalidateRect(h,nullptr,FALSE);break;
        case WM_TIMER:if(w==2)tipTick();return 0;
        case WM_MOUSEMOVE:hover(hit(GET_X_LPARAM(l),GET_Y_LPARAM(l)));return 0;
        case WM_MOUSEWHEEL:scroll(short(HIWORD(w))>0?-1:1);return 0;
        case WM_VSCROLL:
            switch(LOWORD(w)){
                case SB_LINEUP:scroll(-1);break;
                case SB_LINEDOWN:scroll(1);break;
                case SB_PAGEUP:scroll(-choices.pageSize);break;
                case SB_PAGEDOWN:scroll(choices.pageSize);break;
                case SB_TOP:scroll(-choices.lines);break;
                case SB_BOTTOM:scroll(choices.lines);break;
                case SB_THUMBTRACK:case SB_THUMBPOSITION:scroll(int(HIWORD(w))-choices.first);break;
            }
            return 0;
        case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
            pressed=hit(GET_X_LPARAM(l),GET_Y_LPARAM(l));
            if(pressed!=-1){keyboard=false;SetFocus(h);SetCapture(h);}
            return 0;
        case WM_LBUTTONUP:{
            auto i=pressed;pressed=-1;
            if(GetCapture()==h)ReleaseCapture();
            if(i!=-1 && i==hit(GET_X_LPARAM(l),GET_Y_LPARAM(l)))toggle(i);
            return 0;
        }
        case WM_CAPTURECHANGED:pressed=-1;break;
        case WM_CONTEXTMENU:case WM_RBUTTONUP:hover(-1);menu();return 0;
        case WM_DESTROY:hover(-1);view=nullptr;break;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
}
HWND attach(HWND parent,int id,int rowHeight,void (*changed)(),void (*showMenu)()){
    pitch=rowHeight;
    notify=changed;menu=showMenu;
#ifdef _WIN32
    view=GetDlgItem(parent,id);
    if(!SetWindowSubclass(view,proc,1,0))return nullptr;
#else
    view=SWELL_CreateDialog(nullptr,nullptr,parent,(DLGPROC)proc,0);
    if(view)SetWindowLong(view,GWL_ID,id);
    if(view)bar.attach();
#endif
    return view;
}
void detach(){
#ifndef _WIN32
    if(view && bar.themed)bar.uninit(view);
#endif
    bar={};
}
void populate(::sound_search::Suggestions rows){
    hover(-1);
    keyboard=false;
    pressed=-1;
    choices.assign(std::move(rows));
}
int layout(int width){
    if(choices.items.empty())return 0;
    hover(-1);
    auto parent=GetParent(view);
    auto dc=GetDC(parent);
#ifdef _WIN32
    auto old=SelectObject(dc,HFONT(SendMessage(parent,WM_GETFONT,0,0)));
#endif
    choices.layout(width,pitch,[&](const std::string& value){
        if(!dc)return int(value.size())*pitch/4;
        RECT r{};
        text(dc,value,r,DT_CALCRECT);
        return int(r.right-r.left);
    });
#ifdef _WIN32
    if(old)SelectObject(dc,old);
#endif
    if(dc)ReleaseDC(parent,dc);
    return std::min(choices.lines,choices.autoRows)*pitch;
}
void setViewport(int height,int inset){
    topInset=inset;
    choices.setPageSize(height/pitch);
    if(keyboard && choices.cursor>=0)choices.focus(choices.cursor);
    bar.sync();
    InvalidateRect(view,nullptr,FALSE);
}
bool key(int code){
    if(choices.items.empty())return false;
    int i=choices.cursor;
    switch(code){
        case VK_SPACE:toggle(i<0?0:i);return true;
        case VK_HOME:i=0;break;
        case VK_END:i=int(choices.items.size())-1;break;
        case VK_PRIOR:case VK_NEXT:{
            if(i<0){i=0;break;}
            int line=std::clamp(choices.items[i].line+(code==VK_NEXT?choices.pageSize:-choices.pageSize),
                                0,choices.lines-1);
            while(i>0 && choices.items[i].line>line)--i;
            while(i+1<int(choices.items.size()) && choices.items[i].line<line)++i;
            break;
        }
        case VK_LEFT:--i;break;
        case VK_RIGHT:++i;break;
        case VK_UP:case VK_DOWN:{
            if(i<0){i=0;break;}
            const auto& current=choices.items[i];
            auto line=current.line+(code==VK_UP?-1:1);
            int best=0;
            for(int j=0;j<int(choices.items.size());++j){
                const auto& c=choices.items[j];
                if(c.line!=line)continue;
                int distance=std::abs(c.x-current.x);
                if(choices.items[i].line!=line || distance<best){best=distance;i=j;}
            }
            break;
        }
        default:return false;
    }
    keyboard=true;
    choices.focus(i);
    bar.sync();
    hover(-1);
    InvalidateRect(view,nullptr,FALSE);
    return true;
}
}
