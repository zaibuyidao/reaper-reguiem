#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#endif
#include "tab_strip.hpp"
#if defined(__APPLE__) && defined(REQUIEM_ENABLE_EXPLORER_STARTUP)
#include "modules/explorer_startup/explorer_startup.hpp"
#endif
#include "preview_io.hpp"
#include "silence.hpp"
#include <algorithm>
#include <chrono>
#include <deque>

namespace media::browser_tabs {
namespace {
constexpr int stripId=0x72c2;
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;
HWND bar{};
int (*color)(const char*,int){};
strip::Tooltip tooltip{};
Clock::time_point entered{};
std::string shownTip;
POINT tipPoint{};
RECT bounds{};
enum Part { None,Back,Forward,Plus,Page,Cross };
struct Hit {
    Part part=None;
    int index=-1;
    bool operator==(Hit other) const {return part==other.part && index==other.index;}
} hot,pressed;
struct Drag {
    int anchor{},first=-1,marker=-1,target=-1;
    Clock::time_point scrollAt{};
    bool active() const {return first>=0;}
} drag;
void hideTip(){
    if(shownTip.empty())return;
    shownTip.clear();
    tooltip("",0,0,false);
}
std::wstring title(const Tab& tab){
    if(!tab.name.empty())return tab.name;
    auto& f=tab.search.filter;
    if(tab.side.page==2){
        if(!tab.similar.draft.empty())return audition::decode(tab.similar.draft.c_str());
        if(tab.similar.result)return L"Similarity · "+std::to_wstring(tab.similar.result->scores.size());
        return L"Similarity";
    }
    if(tab.side.page==1){
        if(!tab.side.catId.empty())return L"UCS · "+audition::decode(tab.side.catId.c_str());
        if(!tab.side.category.empty())return L"UCS · "+audition::decode(tab.side.category.c_str());
        if(!tab.side.query.empty())return L"UCS · "+audition::decode(tab.side.query.c_str());
        return L"UCS";
    }
    if(!f.search.empty())return f.search;
    if(!f.metadata.label.empty())return f.metadata.label;
    if(!f.ucs.label.empty())return f.ucs.label;
    auto label=f.path.empty()?tab.location:f.path;
#if defined(__APPLE__) && defined(REQUIEM_ENABLE_EXPLORER_STARTUP)
    if(label.empty() && session().tabs.size()==1)
        label=requiem::explorer_startup::openingLocation(GetParent(bar));
#endif
    auto last=label.find_last_not_of(L"/\\");
    if(last!=label.npos && last>1){
        auto sep=label.find_last_of(L"/\\",last);
        if(sep!=label.npos)label=label.substr(sep+1,last-sep);
    }
    return label.empty()?L"PeekTree":label;
}
void drawTitle(HDC dc,const std::wstring& name,RECT& area,int flags){
    flags|=DT_SINGLELINE|DT_NOPREFIX;
#ifdef _WIN32
    DrawTextW(dc,name.c_str(),-1,&area,flags);
#else
    DrawText(dc,silence::utf8(name).c_str(),-1,&area,flags);
#endif
}
int measure(HDC dc,const std::wstring& name){
    RECT text{};
    drawTitle(dc,name,text,DT_CALCRECT);
    return int(text.right-text.left);
}
struct Layout {
    struct Slot {
        int index,width;
        std::wstring name;
        std::string tip;
        int left{};
    };
    std::deque<Slot> visible;
    int h{},button{},end{},padding{},trailing{};
    void arrange(HDC dc,const RECT& area){
        auto& s=session();
        int first=visible.empty()?0:visible.front().index;
        visible.clear();
        h=std::max(1,int(area.bottom-area.top));
        int w=std::max(1,int(area.right-area.left));
        button=std::min(h,w/6);
        end=2*button;
        padding=h/3;
        // Reserve the close target even when hidden so hover never moves a tab.
        trailing=s.tabs.size()>1?h*3/4:padding;
        int room=w-3*button;
        int cap=std::min(6*h,room);
        auto add=[&](int i){
            auto name=title(s.tabs[i]);
            int text=measure(dc,name);
            int width=std::min(cap,padding+std::max(padding,text)+trailing);
            if(width>room)return false;
            std::string tip;
            int available=width-padding-trailing;
            if(text>available){
                tip=silence::utf8(name);
#ifndef _WIN32
                // SWELL backends may clip without drawing DT_END_ELLIPSIS.
                size_t lo=0,hi=name.size();
                while(lo<hi){
                    size_t mid=(lo+hi+1)/2;
                    if(measure(dc,name.substr(0,mid)+L"\u2026")<=available)lo=mid;
                    else hi=mid-1;
                }
                name.resize(lo);
                name+=L'\u2026';
#endif
            }
            Slot slot{i,width,std::move(name),std::move(tip)};
            if(!visible.empty() && i<visible.front().index)visible.push_front(std::move(slot));
            else visible.push_back(std::move(slot));
            room-=width;
            return true;
        };
        // Keep the active tab visible. Preserve the previous left edge when
        // possible, then fill any spare space after a resize or a close.
        int origin=drag.active()?drag.first:s.current;
        if(origin>=int(s.tabs.size()) || !add(origin))return;
        int left=origin;
        if(drag.active())first=origin;
        while(left>first && add(left-1))--left;
        for(int i=origin+1;i<int(s.tabs.size());++i)if(!add(i))break;
        // Backfilling during an edge drag can undo the scroll when the
        // next tab is wider than the one that just scrolled out.
        if(!drag.active())while(left>0 && add(left-1))--left;
        for(auto& slot:visible){
            slot.left=end;
            end+=slot.width;
        }
    }
    Hit hit(int x,int y) const {
        if(x<0 || y<0 || y>=h || x>=end+button)return {};
        if(x<button)return {Back};
        if(x<2*button)return {Forward};
        if(x>=end)return {Plus};
        for(auto& slot:visible){
            int right=slot.left+slot.width;
            if(x>=right)continue;
            bool cross=session().tabs.size()>1 && x>=right-trailing;
            return {cross?Cross:Page,slot.index};
        }
        return {};
    }
} geometry;
void dragTo(int x,int y){
    if(pressed.part!=Page || session().tabs.size()<2 || geometry.visible.empty())return;
    if(!drag.active()){
        if(std::abs(x-drag.anchor)<std::max(4,geometry.h/6))return;
        drag.first=geometry.visible.front().index;
        drag.scrollAt=Clock::now()+350ms;
    }
    int target=-1,marker=-1;
    if(y>=-geometry.h && y<2*geometry.h){
        // Dropping past a neighbour's midpoint inserts after that tab.
        int gap=geometry.visible.front().index;
        marker=2*geometry.button;
        for(auto& slot:geometry.visible){
            if(x<slot.left+slot.width/2)break;
            marker=slot.left+slot.width;
            gap=slot.index+1;
        }
        target=gap-(gap>pressed.index);
        if(target==pressed.index)marker=-1;
    }
    if(drag.target!=target || drag.marker!=marker){
        drag.target=target;
        drag.marker=marker;
        strip::redraw();
    }
}
void paint(HDC dc){
    RECT area{};GetClientRect(bar,&area);
    int bg=GetSysColor(COLOR_3DFACE),fg=GetSysColor(COLOR_BTNTEXT);
#ifdef _WIN32
    auto saved=SaveDC(dc);
    auto parent=GetParent(bar);
    auto brush=(HBRUSH)SendMessage(parent,WM_CTLCOLORSTATIC,WPARAM(dc),LPARAM(bar));
    LOGBRUSH lb{};
    if(brush && GetObjectW(brush,sizeof(lb),&lb) && lb.lbStyle==BS_SOLID)bg=lb.lbColor;
    fg=GetTextColor(dc);
    if(auto font=SendMessage(GetDlgItem(parent,1001),WM_GETFONT,0,0))SelectObject(dc,(HFONT)font);
#elif defined(__linux__)
    int back=color?color("col_main_bg",0):-1,ink=color?color("col_main_text",0):-1;
    if(back>=0)bg=back;
    if(ink>=0)fg=ink;
#endif
    auto mix=[&](int amount){
        auto blend=[amount](int a,int b){return (a*(100-amount)+b*amount)/100;};
        return RGB(blend(GetRValue(bg),GetRValue(fg)),blend(GetGValue(bg),GetGValue(fg)),
                   blend(GetBValue(bg),GetBValue(fg)));
    };
#ifdef __APPLE__
    SWELL_FillDialogBackground(dc,&area,0);
#else
    auto paper=CreateSolidBrush(bg);
    FillRect(dc,&area,paper);
    DeleteObject(paper);
#endif
    SetBkMode(dc,TRANSPARENT);
    geometry.arrange(dc,area);
    int h=geometry.h,cy=h/2,d=std::max(2,h/6);
    auto fill=[&](int l,int r,int weight){
        auto shade=mix(weight);
        auto brush=CreateSolidBrush(shade);
        auto pen=CreatePen(0,1,shade);
        auto a=SelectObject(dc,brush),b=SelectObject(dc,pen);
        RoundRect(dc,l,2,r,h-2,h/3,h/3);
        SelectObject(dc,a);SelectObject(dc,b);
        DeleteObject(brush);DeleteObject(pen);
    };
    auto stroke=[&](int ink,auto draw){
        auto pen=CreatePen(0,std::max(1,h/15),ink);
        auto old=SelectObject(dc,pen);
        draw();
        SelectObject(dc,old);DeleteObject(pen);
    };
    auto line=[&](int x,int y,int u,int v){
        MoveToEx(dc,x,y,nullptr);LineTo(dc,u,v);
    };
    auto& s=session();
    auto button=[&](Part part,int left,bool enabled){
        int x=left+geometry.button/2;
        if(enabled && hot.part==part)fill(left+1,left+geometry.button-1,pressed.part==part?20:10);
        stroke(mix(!enabled?26:hot.part==part?100:75),[&]{
            if(part==Plus){
                line(x-d-1,cy,x+d+2,cy);
                line(x,cy-d-1,x,cy+d+2);
            }else{
                int dx=part==Back?d+1:-d-1;
                line(x+dx/2,cy-d-1,x+dx/2-dx,cy);
                LineTo(dc,x+dx/2,cy+d+1);
            }
        });
    };
    button(Back,0,s.current>0);
    button(Forward,geometry.button,s.current+1<int(s.tabs.size()));
    button(Plus,geometry.end,true);
    for(auto& slot:geometry.visible){
        int i=slot.index,x=slot.left,right=x+slot.width;
        bool active=i==s.current,hover=(drag.active()?pressed:hot).index==i;
        if(active || hover)fill(x+1,right-1,active?16:8);
        else if(i!=geometry.visible.front().index && i-1!=s.current && hot.index!=i-1)
            stroke(mix(16),[&]{line(x,cy-d-2,x,cy+d+3);});
        RECT text{x+geometry.padding,0,right-geometry.trailing,h};
        SetTextColor(dc,active?fg:mix(85));
        drawTitle(dc,slot.name,text,DT_VCENTER|DT_END_ELLIPSIS);
        if(!drag.active() && s.tabs.size()>1 && (active || hover)){
            int u=right-h*2/5,k=std::max(2,h/9);
            stroke(mix(hover && hot.part==Cross?100:60),[&]{
                line(u-k,cy-k,u+k+1,cy+k+1);line(u+k,cy-k,u-k-1,cy+k+1);
            });
        }
    }
    if(drag.marker>=0){
        int x=drag.marker;
        stroke(fg,[&]{line(x,3,x,h-3);line(x+1,3,x+1,h-3);});
    }
#ifdef _WIN32
    if(saved)RestoreDC(dc,saved);
#endif
}
void hover(Hit next){
    if(next==hot)return;
    hideTip();
    entered=Clock::now();
    hot=next;
    strip::redraw();
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){paint(HDC(w));return 0;}
    if(msg==WM_MOUSELEAVE)hover({});
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        if(dc)paint(dc);
        EndPaint(h,&ps);
        return 0;
    }
    auto hit=[&]{return geometry.hit(GET_X_LPARAM(l),GET_Y_LPARAM(l));};
    if(msg==WM_MOUSEMOVE){
#ifdef _WIN32
        TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,h,0};TrackMouseEvent(&t);
#endif
        if(pressed.part==None)hover(hit());
        else dragTo(GET_X_LPARAM(l),GET_Y_LPARAM(l));
        return 0;
    }
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK){
        hideTip();
        drag={};
        drag.anchor=GET_X_LPARAM(l);
        pressed=hit();
        if(pressed.part!=None)SetCapture(h);
        strip::redraw();
        return 0;
    }
    if(msg==WM_CAPTURECHANGED){
        pressed={};
        drag={};
        hover({});
        strip::redraw();
    }
    if(msg==WM_LBUTTONUP){
        auto was=pressed;
        if(drag.active())dragTo(GET_X_LPARAM(l),GET_Y_LPARAM(l));
        auto drop=drag;
        pressed={};
        drag={};
        if(GetCapture()==h)ReleaseCapture();
        if(drop.active()){
            moveTab(was.index,drop.target);
            strip::redraw();
        }else if(was==hit()){
            int current=session().current;
            switch(was.part){
                case Back:select(current-1);break;
                case Forward:select(current+1);break;
                case Plus:add();break;
                case Page:select(was.index);break;
                case Cross:close(was.index);break;
                default:break;
            }
        }
        hover({});
        return 0;
    }
    if(msg==WM_MBUTTONDOWN || msg==WM_RBUTTONDOWN)hover({});
    if(msg==WM_MBUTTONUP){hover({});if(pressed.part==None)close(hit().index);return 0;}
    if(msg==WM_RBUTTONUP){
        hover({});
        if(pressed.part!=None)return 0;
        POINT at{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        ClientToScreen(h,&at);
        auto index=hit().index;
        menu(index<0?session().current:index,at);
        hover({});
        return 0;
    }
    if(msg==WM_CONTEXTMENU)return 0;
    if(msg==WM_MOUSEWHEEL){
        hover({});
        if(pressed.part!=None)return 0;
        select(session().current+(short(HIWORD(w))>0?-1:1));
        return 0;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
}
namespace strip {
bool create(HWND explorer,int (*theme)(const char*,int),Tooltip showTip){
    color=theme;
    tooltip=showTip;
#ifdef _WIN32
    bar=CreateWindowExW(0,L"Static",L"Media Explorer tabs",WS_CHILD|SS_NOTIFY|WS_CLIPSIBLINGS,
        0,0,0,0,explorer,HMENU(INT_PTR(stripId)),nullptr,nullptr);
    if(bar && !SetWindowSubclass(bar,proc,1,0)){destroy();return false;}
#else
    bar=SWELL_CreateDialog(nullptr,nullptr,explorer,(DLGPROC)proc,0);
    if(bar)SetWindowLong(bar,GWL_ID,stripId);
#endif
    return bar!=nullptr;
}
void place(RECT area){
    if(!bar)return;
    if(bounds.left!=area.left || bounds.top!=area.top || bounds.right!=area.right || bounds.bottom!=area.bottom){
        bounds=area;
        if(area.bottom>area.top)
            SetWindowPos(bar,nullptr,area.left,area.top,area.right-area.left,area.bottom-area.top,
                         SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
        redraw();
    }
    bool show=area.bottom>area.top;
    if(!show)hover({});
    if(bool(IsWindowVisible(bar))!=show)ShowWindow(bar,show?SW_SHOWNA:SW_HIDE);
}
void update(){
    if(!bar || (hot.part==None && !drag.active()))return;
    POINT p{};GetCursorPos(&p);
    POINT local=p;
    ScreenToClient(bar,&local);
    if(drag.active()){
        if(geometry.visible.empty() || GetCapture()!=bar)return;
        auto now=Clock::now();
        if(now>=drag.scrollAt && local.y>=0 && local.y<geometry.h){
            int first=geometry.visible.front().index;
            if(local.x<2*geometry.button && first>0)drag.first=first-1;
            else if(local.x>=geometry.end && geometry.visible.back().index+1<int(session().tabs.size()))drag.first=first+1;
            if(drag.first!=first){drag.scrollAt=now+220ms;redraw();}
        }
        dragTo(local.x,local.y);
        return;
    }
    if(pressed.part!=None)return;
    if(WindowFromPoint(p)!=bar){hover({});return;}
    hover(geometry.hit(local.x,local.y));
    if(hot.part!=Page || !tooltip || Clock::now()-entered<400ms)return;
    for(auto& slot:geometry.visible)if(slot.index==hot.index){
        if(slot.tip.empty()){hideTip();return;}
        // REAPER dismisses its own tooltip on pointer movement, even if
        // the pointer stays within the same title.
        if(slot.tip==shownTip && p.x==tipPoint.x && p.y==tipPoint.y)return;
        tipPoint=p;
        shownTip=slot.tip;
        tooltip(shownTip.c_str(),p.x+12,p.y+16,true);
        return;
    }
}
void redraw(){if(bar)InvalidateRect(bar,nullptr,FALSE);}
void destroy(){
    hideTip();
    if(bar && IsWindow(bar))DestroyWindow(bar);
    bar=nullptr;bounds={};pressed=hot={};geometry={};drag={};tooltip=nullptr;
}
}
int layout(HWND explorer,RECT area,int height){
    if(!bar || GetParent(bar)!=explorer)return 0;
    height+=2*std::max(3,height/7);
    if(area.bottom-area.top<height*2 || area.right-area.left<height*3 || !IsWindowVisible(GetDlgItem(explorer,1001))){
        strip::place({});
        return 0;
    }
    area.bottom=area.top+height;
    strip::place(area);
    return height;
}
int listTop(int top){return top==bounds.bottom?bounds.top:top;}
void resize(int right){
    if(!bar || !bounds.bottom || right==bounds.right || right<=bounds.left)return;
    auto area=bounds;
    area.right=right;
    strip::place(area);
}
}
