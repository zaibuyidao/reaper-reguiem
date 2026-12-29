#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#endif
#include "search_tags.hpp"
#include "search_state.hpp"
#include "search_translation.hpp"
#include "right_sidebar.hpp"
#include "ucs_reader.hpp"
#include "preview_io.hpp"
#include "search_lock.hpp"
#include "rows.hpp"
#include "folder_menu.hpp"
#include "silence.hpp"
#include <algorithm>
#include <chrono>

namespace media::search_tags {
namespace {
constexpr int searchId=1015,leadingPath=42052,enterOnly=42051,lockId=0x72c0,folderId=0x72c1;
constexpr char settingKey[]="EnableSearchTags";
constexpr auto mainField=translate::Field::main;
bool featureEnabled=true;
void (*saveSetting)(const char*,const char*,const char*,bool){};
using Clock=std::chrono::steady_clock;
requiem::RowResolver* rows{};
requiem::RowResolver::ToggleState toggle{};
int (*theme)(const char*,int){};
void (*tooltip)(const char*,int,int,bool){};
int (*listInset)(HWND,RECT,int){};
HWND owner{},box{},panel{},button{},folderButton{},hot{};
bool databaseMode{};
std::wstring scopeLocation;
#ifdef _WIN32
HWND edit{};
const std::wstring* nativeQuery{};
#endif
NavigationTheme navigation;
bool locked{},tipVisible{},fresh{},selectAfterEnter{};
Clock::time_point entered{};
Filter active;
int restoreField{};
std::wstring observed;
bool applying{},restoreLeading{},commit{},editing{},arranging{},refreshScope{};
Clock::time_point changed{};
int hovered=-1,pressed=-1;
struct Tag {
    std::wstring label;
    bool path=false;
    RECT rect{};
};
std::vector<Tag> tags;
int scroll{},limit{};
bool reveal{};
void highlight(HWND on){
    if(hot==on)return;
    if(hot)InvalidateRect(hot,nullptr,FALSE);
    hot=on;
    entered=Clock::now();
    if(tipVisible)tooltip("",0,0,false);
    tipVisible=false;
    if(hot)InvalidateRect(hot,nullptr,FALSE);
}
void hover(int i){
    if(hovered==i)return;
    hovered=i;
    if(panel)InvalidateRect(panel,nullptr,FALSE);
}
ResultTag resultTag;
void refresh(){
    tags.clear();
    if(resultTag.dismiss)tags.push_back({resultTag.label});
    if(!active.path.empty())tags.push_back({L"Pathname: "+active.path,true});
    if(!active.ucs.label.empty())tags.push_back({active.ucs.label});
    if(!active.metadata.label.empty())tags.push_back({active.metadata.label});
    for(const auto& term:active.previous)tags.push_back({L"Search: "+term});
    if(!active.search.empty())tags.push_back({L"Search: "+active.search});
    hovered=pressed=-1;
    if(panel)InvalidateRect(panel,nullptr,FALSE);
}
bool option(int id){
    return toggle && toggle(32063,id)==1;
}
void leading(bool required){
    if(!owner || !IsWindow(owner) || !toggle)return;
    if(required && toggle(32063,leadingPath)==0){
        restoreLeading=true;
        SendMessage(owner,WM_COMMAND,leadingPath,0);
    }else if(!required && restoreLeading){
        restoreLeading=false;
        if(option(leadingPath))SendMessage(owner,WM_COMMAND,leadingPath,0);
    }
}
// Only enable a disabled native field for the lifetime of its chip.
void searchFields(){
    leading(!active.path.empty() || active.metadata.leadingPath);
    int field=active.metadata.searchField;
    if(!owner || !IsWindow(owner) || !toggle){restoreField=0;return;}
    if(restoreField && restoreField!=field){
        if(option(restoreField))SendMessage(owner,WM_COMMAND,restoreField,0);
        restoreField=0;
    }
    if(field && toggle(32063,field)==0){
        restoreField=field;
        SendMessage(owner,WM_COMMAND,field,0);
    }
}
void writeQuery(const std::wstring& query){
#ifdef _WIN32
    // An Enter submission selects a history entry. Leaving it selected
    // can make REAPER restore that entry instead of applying our new text.
    if(SendMessage(box,CB_GETCURSEL,0,0)!=CB_ERR)SendMessage(box,CB_SETCURSEL,WPARAM(-1),0);
    SetWindowTextW(box,query.c_str());
    if(GetFocus()==box || IsChild(box,GetFocus())){
        auto pos=query.size();
        if(scopeLocation.empty() && locked && active.grouped() && pos>=2 && query.compare(pos-2,2,L" )")==0)pos-=2;
        SendMessage(box,CB_SETEDITSEL,0,MAKELPARAM(pos,pos));
    }
#else
    SetDlgItemText(owner,searchId,silence::utf8(query).c_str());
#endif
}
// REAPER reads the filter synchronously on CBN_EDITCHANGE. Keep a
// database scope out of the editable keyword text.
void submitQuery(const std::wstring& query,const std::wstring& visible){
    auto notify=[]{
        SendMessage(owner,WM_COMMAND,MAKEWPARAM(searchId,CBN_EDITCHANGE),LPARAM(box));
    };
#ifdef _WIN32
    if(edit && query!=visible){
        if(SendMessage(box,CB_GETCURSEL,0,0)!=CB_ERR || rows->search()!=visible)writeQuery(visible);
        nativeQuery=&query;
        notify();
        nativeQuery=nullptr;
        return;
    }
#endif
    writeQuery(query);
    notify();
    if(query!=visible)writeQuery(visible);
}
// Keep REAPER responsible for matching files, search history and ordering.
// Explicit tag actions must also work with "update only on Enter" enabled.
void apply(Filter filter,bool force,bool fromDatabase=false){
    if(!box || applying)return;
    if(translate::busy(mainField))translate::cancel(mainField);
    applying=true;
    bool different=active.path!=filter.path || active.search!=filter.search ||
        active.previous!=filter.previous || active.ucs.expression!=filter.ucs.expression ||
        active.ucs.label!=filter.ucs.label || active.metadata.label!=filter.metadata.label ||
        active.metadata.expression!=filter.metadata.expression;
    if(different && !force)reveal=true;
    if(fromDatabase)scopeLocation=rows->location();
    else if(filter.metadata.label.empty() && filter.ucs.expression.empty() && (filter.path.empty() || active.path!=filter.path))scopeLocation.clear();
    active=std::move(filter);
    searchFields();
    const auto query=active.query();
    // Leave the native edit alone while typing a valid combined expression.
    // In particular a trailing space is often the start of the next word.
    auto prefix=L"\""+active.path+L"\"";
    bool scoped=observed.compare(0,prefix.size(),prefix)==0 &&
        (observed.size()==prefix.size() || observed[prefix.size()]==L' ');
    const bool tagOnly=!scopeLocation.empty();
    auto visible=tagOnly?active.prefix()+active.search:query;
    auto last=observed.find_last_not_of(L" \t");
    bool compose=locked && observed.substr(0,last+1)!=visible;
    if(force || compose || tagOnly || (!active.path.empty() && !scoped && observed!=active.path)){
        const bool enter=option(enterOnly);
        if(enter)SendMessage(owner,WM_COMMAND,enterOnly,0);
        if(tagOnly && !force && !compose)visible=observed;
        submitQuery(query,visible);
        if(enter)SendMessage(owner,WM_COMMAND,enterOnly,0);
        observed=rows->search();
    }
    editing=commit=applying=false;
    if(different)refresh();
}
void openFolders(){
    auto folders=rows->databaseFolders();
    if(!folders)return;
    auto location=rows->location();
    auto anchor=folderButton;
    highlight(nullptr);
    auto path=chooseDatabaseFolder(anchor,folders->menuRoot());
    if(path.empty() || !featureEnabled || anchor!=folderButton ||
       location!=rows->location() || folders!=rows->databaseFolders())return;
    filterFolder(owner,path);
}
void removeTag(int index){
    if(resultTag.dismiss && index--==0){resultTag.dismiss();return;}
    auto next=active;
    next.remove(index);
    apply(std::move(next),true);
}
void toggleLock(){
    translate::cancel(mainField);
    locked=!locked;
    fresh=locked;
    selectAfterEnter=false;
    if(!locked)apply({},true);
    InvalidateRect(button,nullptr,FALSE);
}
RECT bounds(HWND h){
    RECT r{};
    if(!h || !GetWindowRect(h,&r))return {};
    POINT a{r.left,r.top},b{r.right,r.bottom};
    auto parent=owner?owner:GetParent(h);
    ScreenToClient(parent,&a);ScreenToClient(parent,&b);
    return {a.x,std::min(a.y,b.y),b.x,std::max(a.y,b.y)};
}
void place(HWND h,const RECT& r){
    SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
        SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
}
// Remember only the inset we own. A host resize may already have moved a
// pane back to its native top, with a new bottom or splitter position.
struct Pane {
    HWND h{};
    int top{},shifted{};
    RECT native(HWND child){
        auto r=bounds(child);
        if(h==child && shifted && r.top==shifted)r.top=top;
        h=child;
        return r;
    }
    void inset(RECT r,int height){
        if(!h)return;
        top=r.top;
        r.top+=height;
        shifted=height?r.top:0;
        if(bounds(h).top!=r.top && r.bottom>r.top)place(h,r);
    }
    void restore(){
        if(h && IsWindow(h) && shifted)inset(native(h),0);
        *this={};
    }
} tree,list;

// Compose additional rows with the search row in one move from the
// original native bounds. Only search tags also move the shortcut tree.
void placeList(HWND explorer,RECT files,RECT search,int height){
    int inset=height;
    if(listInset){
        auto area=files;
        area.top+=height;
        inset+=listInset(explorer,area,std::max(20,int(search.bottom-search.top)+2));
    }
    list.inset(files,inset);
}

// REAPER puts either the path combo or the search combo immediately after
// Refresh. Both icons keep the same slots when the location changes.
struct NavigationSlots {
    HWND h{};
    int left{},shifted{},side{};
    void moveLeftEdge(RECT r,int x){
        if(r.left==x)return;
        r.left=x;
#ifdef _WIN32
        RECT drop{};
        if(SendMessage(h,CB_GETDROPPEDCONTROLRECT,0,LPARAM(&drop)))
            r.bottom=r.top+(drop.bottom-drop.top);
#endif
        place(h,r);
    }
    void restore(){
        if(h && IsWindow(h)){
            auto r=bounds(h);
            if(r.left==shifted)moveLeftEdge(r,left);
        }
        *this={};
    }
    void layout(){
        auto address=GetDlgItem(owner,1002);
        auto field=address && IsWindowVisible(address)?address:box;
        auto r=bounds(field);
        // The incoming combo may already have the inset from the same
        // native layout pass, even before REAPER changes its visibility.
        int nativeLeft=h && r.left==shifted?left:r.left;
        if(h!=field)restore();
        auto refreshButton=bounds(GetDlgItem(owner,40018));
        left=nativeLeft;
        h=field;
        side=refreshButton.right-refreshButton.left;
        if(side<=0)side=r.bottom-r.top;
        const int inset=2*(side+1);
        bool show=side>0 && r.right-left>inset+side && IsWindowVisible(h);
        shifted=left+(show?inset:0);
        moveLeftEdge(r,shifted);
        if(show){
            int top=refreshButton.bottom>refreshButton.top?refreshButton.top:r.top;
            int bottom=refreshButton.bottom>refreshButton.top?refreshButton.bottom:r.bottom;
            int x=refreshButton.right>0 && refreshButton.right<left?refreshButton.right+1:left;
            for(auto control:{button,folderButton}){
                RECT dest{x,top,x+side,bottom};
                auto old=bounds(control);
                if(control && (old.left!=x || old.right!=dest.right || old.top!=top || old.bottom!=bottom))
                    place(control,dest);
                x+=side+1;
            }
        }
        for(auto control:{button,folderButton})
            if(control && bool(IsWindowVisible(control))!=show)ShowWindow(control,show?SW_SHOWNA:SW_HIDE);
    }
} slots;

#ifdef _WIN32
// REAPER lays out its children in a batch. Don't paint the lock or tags
// until the rest of the row has moved with them.
void moveWithRow(HWND child,int dy){
    if(!child || !dy)return;
    auto old=bounds(child);
    SetWindowPos(child,nullptr,old.left,old.top+dy,0,0,
        SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOREDRAW);
    InvalidateRect(owner,&old,FALSE);
    InvalidateRect(child,nullptr,FALSE);
}

// Reserve both insets before Windows commits the proposed rectangles.
// Otherwise a native control can paint over the extensions mid-resize.
void reserveSpace(HWND h,WINDOWPOS& pos){
    if(pos.flags&SWP_NOMOVE)return;
    if(h==list.h || h==tree.h){
        auto& pane=h==list.h?list:tree;
        if(!pane.shifted || pos.y==pane.shifted)return;
        const int height=pane.shifted-pane.top;
        if(!(pos.flags&SWP_NOSIZE) && pos.cy<height*2)return;
        if(h==list.h)moveWithRow(panel,pos.y-pane.top);
        pane.top=pos.y;
        pos.y+=height;
        pane.shifted=pos.y;
        if(!(pos.flags&SWP_NOSIZE))pos.cy-=height;
        return;
    }
    const int inset=slots.shifted-slots.left;
    if(!button || inset<=0 || pos.x!=slots.left)return;
    if(!(pos.flags&SWP_NOSIZE) && pos.cx<=inset+slots.side)return;
    pos.x+=inset;
    if(!(pos.flags&SWP_NOSIZE))pos.cx-=inset;
    moveWithRow(button,pos.y-bounds(button).top);
    moveWithRow(folderButton,pos.y-bounds(folderButton).top);
}
LRESULT CALLBACK layoutProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,layoutProc,id);
    if(msg==WM_WINDOWPOSCHANGING && l && !arranging)
        reserveSpace(h,*reinterpret_cast<WINDOWPOS*>(l));
    return DefSubclassProc(h,msg,w,l);
}
// REAPER installs an ANSI procedure on its UTF-8 combo boxes. The
// Unicode-only SetWindowSubclass would transcode text before it reaches
// that procedure. Keep its original message encoding during layout.
constexpr wchar_t layoutProperty[]=L"Requiem.ComboLayout";
LRESULT CALLBACK comboLayout(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto next=reinterpret_cast<WNDPROC>(GetPropW(h,layoutProperty));
    if(msg==WM_WINDOWPOSCHANGING && l && !arranging && GetParent(h)==owner)
        reserveSpace(h,*reinterpret_cast<WINDOWPOS*>(l));
    if(msg==WM_NCDESTROY)RemovePropW(h,layoutProperty);
    return CallWindowProcA(next,h,msg,w,l);
}
void watchCombo(HWND h,bool enable){
    auto original=GetPropW(h,layoutProperty);
    auto current=GetWindowLongPtrA(h,GWLP_WNDPROC);
    if(enable && !original && current){
        if(SetPropW(h,layoutProperty,HANDLE(current)) &&
           !SetWindowLongPtrA(h,GWLP_WNDPROC,LONG_PTR(comboLayout)))RemovePropW(h,layoutProperty);
    }else if(!enable && original && current==LONG_PTR(comboLayout)){
        if(SetWindowLongPtrA(h,GWLP_WNDPROC,LONG_PTR(original)))RemovePropW(h,layoutProperty);
    }
}
void watchLayout(bool enable){
    if(!owner || !IsWindow(owner))return;
    for(int id:{1000,1001,1002,searchId}){
        if(auto child=GetDlgItem(owner,id)){
            if((id==1002 || id==searchId) && !IsWindowUnicode(child))watchCombo(child,enable);
            else if(enable)SetWindowSubclass(child,layoutProc,lockId,0);
            else RemoveWindowSubclass(child,layoutProc,lockId);
        }
    }
}
#endif

int hit(int x,int y,bool close){
    for(int i=0;i<int(tags.size());++i){
        const auto& r=tags[i].rect;
        if(x>=r.left && x<r.right && y>=r.top && y<r.bottom &&
           (!close || x>=r.right-(r.bottom-r.top)))return i;
    }
    return -1;
}
int mix(int a,int b,int weight){
    auto channel=[weight](int x,int y){return (x*(100-weight)+y*weight)/100;};
    return RGB(channel(GetRValue(a),GetRValue(b)),channel(GetGValue(a),GetGValue(b)),
               channel(GetBValue(a),GetBValue(b)));
}
int drawText(HDC dc,const std::wstring& text,RECT& r,int flags){
    flags|=DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER;
#ifdef _WIN32
    return DrawTextW(dc,text.c_str(),int(text.size()),&r,flags);
#else
    return DrawText(dc,silence::utf8(text).c_str(),-1,&r,flags);
#endif
}
void drawTags(HDC dc,const RECT& area,int bg,int fg){
    const int height=area.bottom,gap=std::max(3,height/5);
    int total=0;
    // Shorten long paths first, then scroll horizontally once even the
    // minimum readable chip widths no longer fit on one line.
    int available=std::max(0,int(area.right)-gap*(int(tags.size())-1));
    int cap=std::min(int(area.right),std::max(height*6,available/int(tags.size())));
    auto measure=[&](const std::wstring& value){
        RECT text{};
        drawText(dc,value,text,DT_CALCRECT);
        return int(text.right-text.left);
    };
    std::vector<int> widths;
    for(auto& tag:tags){
        int width=measure(tag.label)+height+height/2;
        if(tag.path)width=std::min(width,pathTagWidth);
        widths.push_back(width);
        total+=std::min(width,cap);
    }
    int extra=std::max(0,available-total);
    limit=std::max(0,total-available);
    scroll=reveal?limit:std::min(scroll,limit);
    reveal=false;
    int x=-scroll;
    for(int i=0;i<int(tags.size());i++){
        int width=std::min(widths[i],cap+extra);
        extra-=std::max(0,width-cap);
        auto& r=tags[i].rect;
        r={x,1,x+width,height-1};
        x=r.right+gap;
        if(r.right<=0 || r.left>=area.right)continue;
        auto color=mix(bg,fg,i==hovered?23:15);
        auto fill=CreateSolidBrush(color);
        auto pen=CreatePen(0,1,color);
        auto oldBrush=SelectObject(dc,fill),oldPen=SelectObject(dc,pen);
        // SWELL's RoundRect uses beveled corners. Use circular end caps.
        int diameter=std::min(int(r.bottom-r.top),int(r.right-r.left));
        Ellipse(dc,r.left,r.top,r.left+diameter,r.bottom);
        Ellipse(dc,r.right-diameter,r.top,r.right,r.bottom);
        RECT center{r.left+diameter/2,r.top,r.right-diameter/2,r.bottom};
        FillRect(dc,&center,fill);
        SelectObject(dc,oldPen);SelectObject(dc,oldBrush);
        DeleteObject(pen);DeleteObject(fill);
        RECT text{r.left+height/2,0,r.right-height,area.bottom};
        if(text.right>text.left){
            const auto& tag=tags[i];
            if(tag.path)drawText(dc,pathLabel(tag.label,text.right-text.left,measure),text,DT_END_ELLIPSIS);
            else drawText(dc,tag.label,text,DT_END_ELLIPSIS);
        }
        if(i==hovered){
            int cx=r.right-height/2,cy=height/2,d=std::max(2,height/7);
            auto stroke=CreatePen(0,std::max(1,height/14),fg);
            auto old=SelectObject(dc,stroke);
            MoveToEx(dc,cx-d,cy-d,nullptr);LineTo(dc,cx+d+1,cy+d+1);
            MoveToEx(dc,cx+d,cy-d,nullptr);LineTo(dc,cx-d-1,cy+d+1);
            SelectObject(dc,old);DeleteObject(stroke);
        }
    }
}
void paint(HWND h,HDC dc){
    RECT area{};GetClientRect(h,&area);
    int bg=GetSysColor(COLOR_3DFACE),fg=GetSysColor(COLOR_BTNTEXT);
#ifdef _WIN32
    auto saved=SaveDC(dc);
    auto brush=(HBRUSH)SendMessage(owner,WM_CTLCOLORSTATIC,WPARAM(dc),LPARAM(h));
    LOGBRUSH lb{};
    if(brush && GetObjectW(brush,sizeof(lb),&lb) && lb.lbStyle==BS_SOLID)bg=lb.lbColor;
    fg=GetTextColor(dc);
    if(auto font=SendMessage(box,WM_GETFONT,0,0))SelectObject(dc,(HFONT)font);
#elif defined(__linux__)
    int back=theme?theme("col_main_bg",0):-1,ink=theme?theme("col_main_text",0):-1;
    if(back>=0)bg=back;
    if(ink>=0)fg=ink;
#endif
#ifdef __APPLE__
    SWELL_FillDialogBackground(dc,&area,0);
#else
    auto background=CreateSolidBrush(bg);
    FillRect(dc,&area,background);DeleteObject(background);
#endif
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,fg);
    if(h!=panel){
        navigation.colors(area.right,GetCapture()==h?2:hot==h?1:0,bg,fg);
        auto glyph=h==folderButton ? (databaseMode?Icon::openFolder:Icon::folder)
                                   : (locked?Icon::locked:Icon::unlocked);
        drawIcon(dc,area,glyph,fg,bg);
    }
    else if(!tags.empty())drawTags(dc,area,bg,fg);
#ifdef _WIN32
    if(saved)RestoreDC(dc,saved);
#endif
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){paint(h,HDC(w));return 0;}
    if(msg==WM_MOUSELEAVE){
        if(h==hot)highlight(nullptr);
        if(h==panel)hover(-1);
    }
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        if(dc)paint(h,dc);
        EndPaint(h,&ps);
        return 0;
    }
    if(msg==WM_MOUSEMOVE){
#ifdef _WIN32
        TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,h,0};TrackMouseEvent(&t);
#endif
        if(h!=panel)highlight(h);
        else hover(hit(GET_X_LPARAM(l),GET_Y_LPARAM(l),false));
        return 0;
    }
    if(msg==WM_MOUSEWHEEL && h==panel && limit){
        scroll=std::clamp(scroll+(short(HIWORD(w))>0?-100:100),0,limit);
        hover(-1);InvalidateRect(h,nullptr,FALSE);
        return 0;
    }
    if(msg==WM_SETCURSOR){
        POINT p{};GetCursorPos(&p);ScreenToClient(h,&p);
        SetCursor(LoadCursor(nullptr,h==panel && hit(p.x,p.y,true)>=0?IDC_HAND:IDC_ARROW));
        return TRUE;
    }
    if(msg==WM_LBUTTONDOWN){
        pressed=h!=panel?0:hit(GET_X_LPARAM(l),GET_Y_LPARAM(l),true);
        if(pressed>=0)SetCapture(h);
        if(h!=panel)InvalidateRect(h,nullptr,FALSE);
        return 0;
    }
    if(msg==WM_LBUTTONUP){
        int was=pressed;pressed=-1;
        if(GetCapture()==h)ReleaseCapture();
        if(h!=panel){
            InvalidateRect(h,nullptr,FALSE);
            RECT r{};GetClientRect(h,&r);
            POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if(was>=0 && PtInRect(&r,point)){
                if(h==button)toggleLock();
                else if(h==folderButton && databaseMode)openFolders();
            }
        }else if(was>=0 && was==hit(GET_X_LPARAM(l),GET_Y_LPARAM(l),true))removeTag(was);
        return 0;
    }
    if(msg==WM_CAPTURECHANGED)pressed=-1;
    if(msg==WM_DESTROY && h==panel)panel=nullptr;
    if(msg==WM_DESTROY && h==button)button=nullptr;
    if(msg==WM_DESTROY && h==folderButton)folderButton=nullptr;
    if(msg==WM_DESTROY && h==hot)highlight(nullptr);
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}
HWND create(int id=0){
#ifdef _WIN32
    auto title=id==folderId?L"Filter by database folder":id?L"Search within current results":L"";
    auto h=CreateWindowExW(0,L"Static",title,WS_CHILD|SS_NOTIFY,
        0,0,0,0,owner,HMENU(INT_PTR(id)),nullptr,nullptr);
    if(h && !SetWindowSubclass(h,proc,1,0)){DestroyWindow(h);return nullptr;}
    return h;
#else
    auto h=SWELL_CreateDialog(nullptr,nullptr,owner,(DLGPROC)proc,0);
    if(h && id)SetWindowLong(h,GWL_ID,id);
    return h;
#endif
}
#ifdef _WIN32
// Replacing a selection can start with the same letters as the previous
// search. Check the native selection before the edit consumes it.
LRESULT CALLBACK editProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(nativeQuery){
        if(msg==WM_GETTEXTLENGTH)return LRESULT(nativeQuery->size());
        if(msg==WM_GETTEXT && w && l){
            auto out=reinterpret_cast<wchar_t*>(l);
            auto length=nativeQuery->copy(out,w-1);
            out[length]=0;
            return LRESULT(length);
        }
    }
    if(locked && !applying && !active.search.empty() &&
       (msg==WM_CHAR || msg==WM_PASTE || msg==EM_REPLACESEL || msg==WM_IME_STARTCOMPOSITION)){
        DWORD begin{},end{};
        SendMessage(h,EM_GETSEL,WPARAM(&begin),LPARAM(&end));
        if(!begin && end && end==DWORD(GetWindowTextLengthW(h)))fresh=true;
    }
    if(msg==WM_NCDESTROY)edit=nullptr;
    return DefSubclassProc(h,msg,w,l);
}
#endif
Filter editedFilter(const std::wstring& query){
    auto next=parse(query);
    if(!featureEnabled)return next;
    next.ucs=active.ucs;
    next.metadata=active.metadata;
    if(next.path.empty() && !active.path.empty()){
        next.path=active.path;
        // Backspacing into the quoted path must not turn a partial path
        // into a new keyword. Only the path chip removes the scope.
        if((L"\""+active.path+L"\"").compare(0,query.size(),query)==0)next.search.clear();
    }
    return locked?active.accumulate(std::move(next),fresh):next;
}
bool translateQuery(HWND input,bool appendText){
    if(!option(enterOnly) || applying)return false;
    commit=selectAfterEnter=false;
    auto query=rows->search();
    auto words=editedFilter(query).search;
    if(parse(query).search.empty())words.clear();
    translate::start(mainField,GetParent(input),input,silence::utf8(words),appendText);
    return true;
}
bool submitKeywords(HWND explorer,HWND input,const std::string& text){
    if(!input || applying || (featureEnabled && (owner!=explorer || box!=input)))return false;
    auto next=editedFilter(rows->search());
    next.search=audition::decode(text.c_str());
    if(next.search.empty() || silence::utf8(next.query()).size()>=512)return false;
    if(!featureEnabled){owner=explorer;box=input;}
    apply(std::move(next),true);
    selectAfterEnter=locked;
    return true;
}
void checkTranslation(HWND explorer,HWND input){
    translate::watchMain(input,translateQuery);
    if(translate::busy(mainField) && !option(enterOnly))translate::cancel(mainField);
    auto translated=translate::poll(mainField);
    if(!translated.empty() && !submitKeywords(explorer,input,translated))translate::tooLong(mainField);
}
int key(MSG* msg,accelerator_register_t*){
    if(box && msg->message==WM_KEYDOWN && msg->wParam==VK_RETURN){
        auto focus=GetFocus();
        if(focus==box || (focus && GetParent(focus)==box)){
            submitted();
            selectAfterEnter=locked;
            if(!scopeLocation.empty()){
                editing=true;
#ifdef _WIN32
                if(SendMessage(box,CB_GETDROPPEDSTATE,0,0))return 0;
#endif
                // Avoid a second, unscoped search of just the edit text.
                return 1;
            }
        }
    }
    return 0;
}
accelerator_register_t accelerator{key,true,nullptr};
reaper_plugin_info_t* host{};
bool registered{};
void listenForEnter(bool listen){
    if(!host || registered==listen)return;
    if(listen)registered=host->Register("accelerator",&accelerator)!=0;
    else{
        host->Register("-accelerator",&accelerator);
        registered=false;
    }
}
}
bool enabled(){return featureEnabled;}
State capture(){
    State state{active,rows->search(),!scopeLocation.empty(),locked,fresh};
    if(!featureEnabled)state.filter=parse(state.text);
    else if((editing || observed!=state.text) && !option(enterOnly))state.filter=editedFilter(state.text);
    return state;
}
void restore(HWND explorer,const State& state){
    if(!featureEnabled){
        owner=explorer;
        box=GetDlgItem(owner,searchId);
    }
    if(!box || owner!=explorer)return;
    translate::cancel(mainField);
    locked=featureEnabled && state.locked;
    fresh=locked && state.fresh;
    selectAfterEnter=refreshScope=reveal=false;
    scopeLocation.clear();
    scroll=0;
    apply(featureEnabled?state.filter:parse(state.text),true,featureEnabled && state.scoped);
    // With Enter-only search the text being edited can differ from the
    // committed result list. Restore it without submitting the draft.
    if(observed!=state.text){
        applying=true;
        writeQuery(state.text);
        applying=false;
        observed=rows->search();
        editing=true;
        changed=Clock::now();
    }
    if(button)InvalidateRect(button,nullptr,FALSE);
    refresh();
}
#ifdef REQUIEM_ENABLE_AI_TOOLS
std::string keywords(){
    auto query=rows->search();
    return parse(query).search.empty()?std::string{}:silence::utf8(editedFilter(query).search);
}
bool searchKeywords(HWND explorer,const std::string& text){
    // A plain path filter does not group a single keyword chip. Keep each
    // alternative under that path when a selection generates several terms.
    auto filter=editedFilter(rows->search());
    if(!filter.path.empty() && !filter.grouped() && filter.ucs.expression.empty() &&
       filter.metadata.expression.empty() && text.find(" OR ")!=text.npos)
        return submitKeywords(explorer,GetDlgItem(explorer,searchId),"( "+text+" )");
    return submitKeywords(explorer,GetDlgItem(explorer,searchId),text);
}
#endif
std::wstring galleryFilter(){return featureEnabled?active.query():std::wstring{};}
bool filteringUcs(){return !active.ucs.expression.empty();}
void toggleEnabled(HWND explorer){
    featureEnabled=!featureEnabled;
    if(saveSetting)saveSetting("Requiem",settingKey,featureEnabled?"1":"0",true);
    listenForEnter(featureEnabled);
    if(featureEnabled){
        update(explorer);
        return;
    }
    // Remove the extension's scope and locked terms before handing control
    // back to REAPER. Leave an ordinary, unlocked keyword search intact.
    if(locked)apply({},true);
    else if(!active.path.empty() || !active.ucs.expression.empty() || !active.metadata.label.empty())apply({{},active.search},true);
    detach();
    if(listInset)relayout(explorer);
}
void init(reaper_plugin_info_t* info,requiem::RowResolver& resolver){
    host=info;
    auto read=reinterpret_cast<const char*(*)(const char*,const char*)>(info->GetFunc("GetExtState"));
    saveSetting=reinterpret_cast<decltype(saveSetting)>(info->GetFunc("SetExtState"));
    auto value=read?read("Requiem",settingKey):nullptr;
    featureEnabled=!value || *value!='0';
    rows=&resolver;
    navigation.init(info);
    toggle=reinterpret_cast<decltype(toggle)>(info->GetFunc("GetToggleCommandStateEx"));
    theme=reinterpret_cast<decltype(theme)>(info->GetFunc("GetThemeColor"));
    tooltip=reinterpret_cast<decltype(tooltip)>(info->GetFunc("TrackCtl_SetToolTip"));
    translate::init(info);
    listenForEnter(featureEnabled);
}
void setListInset(int (*reserve)(HWND,RECT,int)){
    listInset=reserve;
    // Without the search row, only the additional inset moved the list.
    if(!reserve && !panel)list.restore();
}
void relayout(HWND explorer){
    if(arranging)return;
    if(!panel){
        if(!listInset || !explorer)return;
        arranging=true;
        auto search=bounds(GetDlgItem(explorer,searchId));
        auto files=list.native(GetDlgItem(explorer,1001));
        placeList(explorer,files,search,0);
        arranging=false;
        return;
    }
    arranging=true;
    if(button)slots.layout();
    auto search=bounds(box);
    auto files=list.native(GetDlgItem(owner,1001));
    auto side=tree.native(GetDlgItem(owner,1000));
    bool sidebar=tree.h && IsWindowVisible(tree.h) && side.top==files.top;
    int height=search.bottom-search.top;
    if(!IsWindowVisible(box) || height<=0 || files.bottom-files.top<height*2 ||
       files.top<search.bottom-2 || files.right<=files.left)height=0;
    placeList(owner,files,search,height);
    tree.inset(side,sidebar?height:0);
    if(height){
        int y=files.top-std::max(0,int(files.top-search.bottom))/2;
        RECT dest{sidebar?std::min(side.left,files.left):files.left,y,right_sidebar::fullRight(files.right),y+height};
        auto old=bounds(panel);
        if(old.left!=dest.left || old.top!=dest.top || old.right!=dest.right || old.bottom!=dest.bottom){
            place(panel,dest);InvalidateRect(panel,nullptr,FALSE);
        }
        if(!IsWindowVisible(panel))ShowWindow(panel,SW_SHOWNA);
    }else if(IsWindowVisible(panel))ShowWindow(panel,SW_HIDE);
    arranging=false;
}
bool hasResultView(){return resultTag.dismiss!=nullptr;}
void setResultTag(ResultTag tag,bool keepFilters){
    resultTag=std::move(tag);
    refresh();
    if(!keepFilters || !owner || !box || !featureEnabled)return;
    if(!scopeLocation.empty())scopeLocation=rows->location();
    if(!active.query().empty())apply(active,true);
}
void submitted(){if(box && !applying && !translate::busy(mainField))commit=true;}
bool command(WPARAM command){
    if(LOWORD(command)==searchId && (HIWORD(command)==CBN_EDITCHANGE || HIWORD(command)==CBN_SELCHANGE))
        translate::cancel(mainField);
    if(!featureEnabled || !box || applying)return false;
    if(LOWORD(command)!=searchId){
        // Refresh rebuilds the native results from the visible keywords.
        if(LOWORD(command)==40018 && !scopeLocation.empty())refreshScope=true;
        return false;
    }
    if(HIWORD(command)==CBN_SELCHANGE){
        fresh=locked;
        if(!scopeLocation.empty())editing=true;
        submitted();
    }
    if(HIWORD(command)!=CBN_EDITCHANGE)return false;
    // Debounce the edit in update() and submit it with the database scope once.
    if(!scopeLocation.empty())return scopeLocation==rows->location();
    if(active.path.empty())return false;
    // Ctrl+A followed by typing replaces the entire native query. Supply
    // the path before REAPER searches, without committing an Enter-only edit.
    auto text=rows->search();
    if(text.empty() || text.front()==L'"' || absolutePath(text))return false;
    if(text.find(L'"')!=text.npos && !parse(text).path.empty())return false;
    if(locked)fresh=true;
    applying=true;
    writeQuery(Filter{active.path,text}.query());
    applying=false;
    return false;
}
void filterUcs(const ucs::Category& category,const ucs::SubCategory* child){
    if(!featureEnabled || !panel || !rows->databaseFolders())return;
    auto next=active;
    auto& scope=next.ucs;
    scope={};
    auto append=[&](const ucs::SubCategory& sub){
        if(!scope.expression.empty())scope.expression+=L" OR ";
        // Match a complete indexed value. A CatID prefix in a file name
        // alone is not evidence that REAPER has read the metadata.
        scope.expression+=L"^"+audition::decode(sub.catId.c_str())+L"$";
    };
    if(child){
        scope.label=L"CatID: "+audition::decode(child->catId.c_str());
        append(*child);
    }else{
        scope.label=L"Category: "+audition::decode(category.name.c_str());
        if(!category.uniquePrefix.empty())scope.compact=L"^"+audition::decode(category.uniquePrefix.c_str());
        for(const auto& sub:category.children)append(sub);
        if(category.children.size()>1)scope.expression=L"( "+scope.expression+L" )";
    }
    if(scope.expression.empty())return;
    scroll=0;
    apply(std::move(next),true,true);
}
bool filterMetadata(HWND explorer,int searchField,bool needsPath,
                    const std::wstring& label,const std::wstring& expression){
    if(!featureEnabled){
        owner=explorer;
        box=GetDlgItem(owner,searchId);
        if(!box || expression.empty() || silence::utf8(expression).size()>=512)return false;
        apply({{},expression},true);
        return true;
    }
    if(!panel || owner!=explorer)return false;
    auto next=active;
    next.metadata={label,expression,searchField,needsPath};
    if(silence::utf8(next.query()).size()>=512)return false;
    scroll=0;
    apply(std::move(next),true,true);
    return true;
}
void filterFolder(HWND explorer,const std::wstring& folder){
    // With tags off, use an ordinary editable native search. No hidden
    // scope, lock or additional controls are required for the gallery.
    if(!featureEnabled){
        owner=explorer;
        box=GetDlgItem(owner,searchId);
    }
    auto next=featureEnabled?active:parse(rows->search());
    next.path=folder;
    apply(std::move(next),true,featureEnabled);
}
void update(HWND explorer){
    auto input=GetDlgItem(explorer,searchId);
    if(!featureEnabled){
        if(owner && !applying && (owner!=explorer || parse(rows->search()).path!=active.path))detach();
        if(listInset)relayout(explorer);
        if constexpr(translate::available)if(!applying)checkTranslation(explorer,input);
        return;
    }
    if(owner!=explorer || input!=box)detach();
    if(!input)return;
    bool initial=!panel;
    if(initial){
        owner=explorer;box=input;
        panel=create();
        if(!panel)return;
        button=create(lockId);
        folderButton=create(folderId);
#ifdef _WIN32
        watchLayout(true);
        COMBOBOXINFO combo{sizeof(combo)};
        if(GetComboBoxInfo(box,&combo) && combo.hwndItem && SetWindowSubclass(combo.hwndItem,editProc,1,0))
            edit=combo.hwndItem;
#endif
    }
    if(bool mode=rows->browsingDatabase(); mode!=databaseMode){
        databaseMode=mode;
        if(folderButton)InvalidateRect(folderButton,nullptr,FALSE);
        if(hot==folderButton)highlight(nullptr);
    }
    relayout();
    if(hot){
        POINT p{};GetCursorPos(&p);
        if(WindowFromPoint(p)!=hot)highlight(nullptr);
        else if(tooltip && !tipVisible && Clock::now()-entered>std::chrono::milliseconds(450)){
            auto folderTip=databaseMode?"Filter by database folder":"Folder filtering is available in databases";
            tooltip(hot==folderButton?folderTip:"Search within current results",p.x+12,p.y+16,true);
            tipVisible=true;
        }
    }
#ifndef _WIN32
    if(hovered>=0){
        POINT p{};GetCursorPos(&p);
        if(WindowFromPoint(p)!=panel)hover(-1);
        else {ScreenToClient(panel,&p);hover(hit(p.x,p.y,false));}
    }
#endif
    if(applying)return;
    if constexpr(translate::available)checkTranslation(explorer,input);
    if(initial)refresh();
    auto query=rows->search();
    if(!scopeLocation.empty() && scopeLocation!=rows->location()){
        // Folder and UCS selections belong to a specific database.
        scopeLocation.clear();
        auto next=active;
        next.path.clear();
        next.ucs={};
        next.metadata={};
        if(query==observed)apply(std::move(next),true);
        else {active=std::move(next);searchFields();refresh();}
        query=rows->search();
    }
    if(refreshScope){
        refreshScope=false;
        if(!scopeLocation.empty() && query==observed && !editing)apply(active,true);
    }
    auto now=Clock::now();
    bool enteredQuery=selectAfterEnter;
    selectAfterEnter=false;
    if(initial || observed!=query){
        observed=query;
        editing=true;
        changed=now;
    }
    auto prepareNext=[&]{
        if(!enteredQuery)return;
        fresh=true;
#ifdef _WIN32
        if(GetFocus()==box || IsChild(box,GetFocus()))SendMessage(box,CB_SETEDITSEL,0,MAKELPARAM(0,-1));
#endif
    };
#ifdef _WIN32
    // Enter can reselect the same history entry without changing its text.
    // Reapply the folder if the native search ran on keywords alone.
    if(commit && !scopeLocation.empty() && SendMessage(box,CB_GETCURSEL,0,0)!=CB_ERR)
        editing=true;
#endif
    if(!editing){commit=false;prepareNext();return;}
    bool ready=initial || commit || query.empty() ||
        (!option(enterOnly) && now-changed>=std::chrono::milliseconds(140));
    commit=false;
    if(!ready)return;
    auto next=editedFilter(query);
    if(locked)fresh=query.empty();
    apply(std::move(next),false);
    prepareNext();
}
void detach(){
    translate::watchMain(nullptr,nullptr);
    arranging=true;
#ifdef _WIN32
    watchLayout(false);
    if(edit && IsWindow(edit))RemoveWindowSubclass(edit,editProc,1);
    edit=nullptr;
#endif
    highlight(nullptr);
    if(folderButton && IsWindow(folderButton))DestroyWindow(folderButton);
    folderButton=nullptr;
    databaseMode=false;
    scopeLocation.clear();
    slots.restore();
    if(button && IsWindow(button))DestroyWindow(button);
    button=nullptr;
    locked=fresh=selectAfterEnter=reveal=false;
    scroll=limit=0;
    if(panel && IsWindow(panel))DestroyWindow(panel);
    panel=nullptr;
    list.restore();tree.restore();
    active={};
    searchFields();
    box=owner=nullptr;
    tags={};observed.clear();
    hovered=pressed=-1;
    commit=editing=arranging=restoreLeading=refreshScope=false;
}
void shutdown(){
    translate::shutdown();
    resultTag={};
    listenForEnter(false);
    host=nullptr;
    saveSetting=nullptr;
    detach();
}
}
