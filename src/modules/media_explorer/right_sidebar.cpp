#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#endif
#include "right_sidebar.hpp"
#include "metadata_panel.hpp"
#include "artwork.hpp"
#include "rows.hpp"
#include "preview_io.hpp"
#include "search_filter.hpp"
#include "preview_path.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace media::right_sidebar {
namespace {
using Clock=std::chrono::steady_clock;
constexpr char shownKey[]="ShowRightSidebar",widthKey[]="RightSidebarWidth";
constexpr int panelId=0x72e0,splitId=panelId+1,divider=5,frame=1;
constexpr int minListWidth=140;
constexpr int tabId=panelId+2,metaId=tabId+1,artId=tabId+2;
constexpr char pageKey[]="RightSidebarPage";
constexpr int cell=160,gap=5,pitch=cell+gap;
bool shown{},showMetadata{};
MetadataPanel metadata;
int preferred{};
void (*save)(const char*,const char*,const char*,bool){};
int (*theme)(const char*,int){};

int scrollWidth(){
#ifdef _WIN32
    return GetSystemMetrics(SM_CXVSCROLL);
#else
    return 14;
#endif
}
int defaultWidth(){return 2*frame+gap+2*pitch+scrollWidth();}

covers::Key orderKey([[maybe_unused]] HWND list){
#ifdef _WIN32
    auto header=ListView_GetHeader(list);
    for(int i=0;i<Header_GetItemCount(header);++i){
        HDITEMW item{};
        item.mask=HDI_FORMAT;
        if(Header_GetItem(header,i,&item) && (item.fmt&(HDF_SORTUP|HDF_SORTDOWN)))
            return (covers::Key(i+1)<<1)|((item.fmt&HDF_SORTDOWN)?1:0);
    }
#endif
    return 0;
}

struct Gallery : Viewport {
    std::vector<covers::Track> paths;
    std::vector<covers::Picture> tiles;
    std::vector<covers::Track> visible;
    std::shared_ptr<const covers::Catalog> catalog;
    std::unique_ptr<covers::Order> plan;
    bool waiting{};
    std::array<std::wstring,3> samples;
    std::wstring query;
    uint64_t version{},sort{};
    Clock::time_point nextCheck{};
    int count=-1,next{},first{},columns=1;
    bool invalid=true,active=false;
    void activate(bool show){
        if(active==show)return;
        active=show;
        covers::setGalleryActive(show);
    }

    void reset(){
        covers::resetGallery();
        plan.reset();
        waiting=false;
        catalog.reset();
        paths.clear();
        tiles.clear();
        visible.clear();
        next=first=offset=limit=0;
    }
    // Resolve native rows only on the UI thread, within a small time budget.
    // The cover worker handles all media reads and preserves this order.
    bool scan(HWND list,requiem::RowResolver& rows){
        auto now=Clock::now();
        bool changed=false;
        int n=ListView_GetItemCount(list);
        if(invalid || n!=count || now>=nextCheck){
            rows.refresh();
            auto filter=rows.search();
            auto key=orderKey(list);
            std::array<std::wstring,3> keys{};
            if(n>0)keys={rows.path(0),rows.path(n/2),rows.path(n-1)};
            if(invalid || n!=count || sort!=key || version!=rows.indexVersion() || filter!=query || keys!=samples){
                reset();
                invalid=false;
                changed=true;
                count=n;
                version=rows.indexVersion();
                sort=key;
                query=std::move(filter);
                samples=std::move(keys);
                catalog=rows.artworkCatalog();
                if(catalog || search_tags::absolutePath(rows.location())){
                    bool full=catalog && catalog->size()==n && query.empty();
                    covers::beginGallery(catalog,full,sort);
                    if(!n)covers::scanGallery({},true);
                    waiting=true;
                }else next=count; // Wait for the background database index.
            }
            nextCheck=now+std::chrono::milliseconds(250);
        }
        auto until=Clock::now()+std::chrono::milliseconds(1);
        if(waiting){
            if(!plan)plan=covers::takeOrder();
            if(!plan)return changed;
            auto decision=plan->validate(count,[&](int i){
                covers::Key id{};
                rows.path(i,&id);
                return id;
            },[&]{return Clock::now()>=until;});
            if(decision==covers::Order::Pending)return changed;
            if(decision==covers::Order::Replay){
                next=count;
                paths.reserve(count);
                covers::replayOrder(std::move(plan));
            }
            waiting=false;
            plan.reset();
        }
        if(next<count && covers::galleryHasRoom()){
            std::vector<covers::Track> batch;
            int end=std::min(next+64,count);
            do{
                covers::Track track;
                track.path=rows.path(next++,&track.id);
                if(!track.path.empty())batch.push_back(std::move(track));
            }while(next<end && Clock::now()<until);
            covers::scanGallery(std::move(batch),next==count);
        }
        auto results=covers::takeGallery();
        for(auto& path:results)paths.push_back(std::move(path));
        return changed || !results.empty();
    }
    RECT imageRect(int i) const {
        int index=first+i;
        int x=frame+gap+index%columns*pitch;
        int y=header+gap+index/columns*pitch-offset;
        return covers::fit(RECT{x,y,x+cell,y+cell},tiles[i]->w,tiles[i]->h);
    }
    int hit(int x,int y) const {
        if(x<frame || x>=frame+width || y<header || y>=header+height)return -1;
        for(int i=0;i<int(tiles.size());++i){
            if(!tiles[i])continue;
            auto r=imageRect(i);
            if(x>=r.left && x<r.right && y>=r.top && y<r.bottom)return i;
        }
        return -1;
    }
    void geometry(HWND panel,bool scanning=false){
        RECT r{};
        GetClientRect(panel,&r);
        size(panel);
        int cols=std::max(1,(width-gap)/pitch);
        if(cols!=columns){
            // Keep the first visible cover in view as the grid reflows.
            offset=(offset/pitch*columns/cols)*pitch+offset%pitch;
            columns=cols;
        }
        int lines=(int(paths.size())+columns-1)/columns;
        extent(panel,lines*pitch+gap);
        first=std::min(int(paths.size()),offset/pitch*columns);
        int last=std::min(int(paths.size()),((offset+height+pitch-1)/pitch)*columns);
        if(!visible.empty() && last-first==int(visible.size()) &&
           std::equal(visible.begin(),visible.end(),paths.begin()+first)){
            // New rows below the viewport only change the scrollbar. Keep
            // checking for visible thumbnails that were still being decoded.
            if(!scanning || refresh())InvalidateRect(panel,nullptr,FALSE);
#ifndef _WIN32
            else{
                RECT track{frame+width,header,r.right,r.bottom};
                InvalidateRect(panel,&track,FALSE);
            }
#endif
            return;
        }
        visible.assign(paths.begin()+first,paths.begin()+last);
        for(auto& item:visible){
            if(item.index<0)continue;
            auto path=catalog->file(item.index).path;
            item.path=audition::decode(std::string(path).c_str());
        }
        covers::galleryViewport(visible);
        tiles.clear();
        refresh();
        InvalidateRect(panel,nullptr,FALSE);
    }
    bool refresh(){
        bool changed=false;
        tiles.resize(visible.size());
        for(size_t i=0;i<visible.size();++i){
            auto pic=covers::find(visible[i].path);
            if(pic!=tiles[i]){tiles[i]=std::move(pic);changed=true;}
        }
        return changed;
    }
} gallery;

Viewport& view(){
    return showMetadata?static_cast<Viewport&>(metadata):static_cast<Viewport&>(gallery);
}
}
void Viewport::size(HWND panel){
    RECT r{};
    GetClientRect(panel,&r);
    height=std::max(1,int(r.bottom)-header-frame);
    width=r.right-2*frame;
#ifndef _WIN32
    width-=scrollWidth();
#endif
    width=std::max(1,width);
}
void Viewport::extent(HWND panel,int pixels){
    limit=std::max(0,pixels-height);
    offset=std::clamp(offset,0,limit);
#ifdef _WIN32
    SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS|SIF_DISABLENOSCROLL};
    si.nMax=limit+height-1;
    si.nPage=height;
    si.nPos=offset;
    SetScrollInfo(panel,SB_VERT,&si,TRUE);
#else
    (void)panel;
#endif
}
#ifndef _WIN32
RECT Viewport::thumb() const {
    int length=std::min(height,std::max(18,int(double(height)*height/(height+limit))));
    int top=header+(limit?int(double(offset)*(height-length)/limit):0);
    return {frame+width+2,top,frame+width+scrollWidth()-2,top+length};
}
#endif
namespace {

struct Pane {
    HWND owner{},list{},panel{},split{},tabs{},meta{},art{};
    int right{},inset{},anchor{},bg=-1,fg=-1,back=-1;
    bool arranging{},dragging{};
    std::wstring pressed;
#ifndef _WIN32
    int thumbGrab=-1;
#endif
} pane;

RECT bounds(HWND window){
    RECT r{};
    if(!window || !GetWindowRect(window,&r))return {};
    POINT a{r.left,r.top},b{r.right,r.bottom};
    ScreenToClient(pane.owner,&a);
    ScreenToClient(pane.owner,&b);
    return {a.x,std::min(a.y,b.y),b.x,std::max(a.y,b.y)};
}
void place(HWND window,RECT dest){
    auto old=bounds(window);
    if(old.left==dest.left && old.top==dest.top && old.right==dest.right && old.bottom==dest.bottom)return;
#ifdef _WIN32
    // When opening the gallery the left portion of the list is already
    // painted. Keep it if only the right edge moved and no redraw was due.
    if(window==pane.list && old.left==dest.left && old.top==dest.top &&
       old.bottom==dest.bottom && old.right>dest.right && !GetUpdateRect(window,nullptr,FALSE)){
        RECT before{},after{};
        GetClientRect(window,&before);
        auto origin=GetScrollPos(window,SB_HORZ);
        if(SetWindowPos(window,nullptr,0,0,dest.right-dest.left,dest.bottom-dest.top,
                        SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW)){
            GetClientRect(window,&after);
            if(before.bottom==after.bottom && origin==GetScrollPos(window,SB_HORZ)){
                ValidateRect(window,nullptr);
                SendMessage(window,WM_NCPAINT,1,0);
                if(auto header=ListView_GetHeader(window))InvalidateRect(header,nullptr,FALSE);
            }else RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME|RDW_ALLCHILDREN);
            return;
        }
    }
#endif
    SetWindowPos(window,nullptr,dest.left,dest.top,dest.right-dest.left,dest.bottom-dest.top,
                 SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
}
#ifdef _WIN32
// Give WM_PRINTCLIENT a bitmap wide enough for the entire drag. Never
// enlarge the live ListView to populate it: its native header can repaint
// over the gallery even if the resize uses SWP_NOREDRAW.
struct DragBuffer {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    int width{},height{},origin{},top{},count{};
    bool needsRefresh{};
    void clear(){
        if(dc){
            if(previous)SelectObject(dc,previous);
            DeleteDC(dc);
        }
        if(bitmap)DeleteObject(bitmap);
        *this={};
    }
    void prepare(int maxWidth){
        auto h=pane.list;
        RECT client{};
        if(!GetClientRect(h,&client) || client.bottom<=0 || maxWidth<=0)return;
        auto src=GetDC(h);
        if(!src)return;
        dc=CreateCompatibleDC(src);
        bitmap=CreateCompatibleBitmap(src,maxWidth,client.bottom);
        ReleaseDC(h,src);
        if(!dc || !bitmap){clear();return;}
        previous=SelectObject(dc,bitmap);
        if(!previous){clear();return;}
        width=maxWidth;height=client.bottom;
        origin=GetScrollPos(h,SB_HORZ);
        top=ListView_GetTopIndex(h);
        count=ListView_GetItemCount(h);
        SendMessage(h,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);
    }
    bool paint(HWND h){
        if(!dc || top!=ListView_GetTopIndex(h) || count!=ListView_GetItemCount(h))return false;
        RECT r{};
        GetClientRect(h,&r);
        int dx=GetScrollPos(h,SB_HORZ)-origin;
        if(dx<0 || dx+r.right>width || r.bottom>height)return false;
        if(!pane.arranging)needsRefresh=true;
        PAINTSTRUCT ps{};
        auto dst=BeginPaint(h,&ps);
        auto clip=ps.rcPaint;
        if(dst)BitBlt(dst,clip.left,clip.top,clip.right-clip.left,clip.bottom-clip.top,
                      dc,clip.left+dx,clip.top,SRCCOPY);
        EndPaint(h,&ps);
        return true;
    }
} dragBuffer;

// Commit all sibling rectangles together. Moving the list first lets
// it scroll pixels through the old divider and the gallery's old bounds.
bool moveDivider(const RECT& list,const RECT& split,const RECT& panel,const RECT& tabs){
    auto batch=BeginDeferWindowPos(4);
    auto add=[&](HWND h,const RECT& r){
        if(batch)batch=DeferWindowPos(batch,h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
                                     SWP_NOZORDER|SWP_NOACTIVATE|(h==pane.list?SWP_NOREDRAW:SWP_NOCOPYBITS));
    };
    add(pane.list,list);
    add(pane.split,split);
    add(pane.panel,panel);
    add(pane.tabs,tabs);
    return batch && EndDeferWindowPos(batch);
}
#endif
void colors(){
    int bg=GetSysColor(COLOR_3DFACE),fg=GetSysColor(COLOR_BTNTEXT),back=bg;
#ifdef _WIN32
    auto tree=GetDlgItem(pane.owner,1000);
    auto ink=TreeView_GetTextColor(tree),paper=TreeView_GetBkColor(tree);
    fg=ink==CLR_NONE?GetSysColor(COLOR_WINDOWTEXT):ink;
    bg=paper==CLR_NONE?GetSysColor(COLOR_WINDOW):paper;
    auto dc=GetDC(pane.panel);
    auto brush=(HBRUSH)SendMessage(pane.owner,WM_CTLCOLORSTATIC,WPARAM(dc),LPARAM(pane.panel));
    LOGBRUSH lb{};
    if(brush && GetObjectW(brush,sizeof(lb),&lb) && lb.lbStyle==BS_SOLID)back=lb.lbColor;
    ReleaseDC(pane.panel,dc);
#else
    if(theme){
        int paper=theme("col_main_bg",0),ink=theme("col_main_text",0);
        if(paper>=0)back=bg=paper&0xffffff;
#ifndef __APPLE__
        if(ink>=0)fg=ink&0xffffff;
#else
        // Cocoa's dialog text follows the system appearance independently
        // of the REAPER theme's main text color.
        (void)ink;
        if(std::abs(int(GetGValue(bg))-int(GetGValue(fg)))<90)
            fg=GetGValue(bg)<128?RGB(225,225,225):RGB(32,32,32);
#endif
    }
#endif
    if(bg==pane.bg && fg==pane.fg && back==pane.back)return;
    pane.bg=bg;pane.fg=fg;pane.back=back;
#ifdef _WIN32
    for(auto h:{pane.panel,pane.meta,pane.art})
        SetWindowTheme(h,GetGValue(bg)<128?L"DarkMode_Explorer":L"Explorer",nullptr);
#endif
    InvalidateRect(pane.tabs,nullptr,TRUE);
    InvalidateRect(pane.panel,nullptr,TRUE);
    InvalidateRect(pane.split,nullptr,TRUE);
}
void fill(HDC dc,RECT r,int color){
    auto brush=CreateSolidBrush(color);
    FillRect(dc,&r,brush);
    DeleteObject(brush);
}
int mix(int weight){
    auto channel=[&](int a,int b){return (a*(100-weight)+b*weight)/100;};
    return RGB(channel(GetRValue(pane.bg),GetRValue(pane.fg)),
               channel(GetGValue(pane.bg),GetGValue(pane.fg)),
               channel(GetBValue(pane.bg),GetBValue(pane.fg)));
}
void paint(HWND h,HDC dc,RECT area){
    if(h==pane.split){
        fill(dc,area,pane.back);
        return;
    }
    if(h==pane.tabs){
#ifdef _WIN32
        fill(dc,area,pane.back);
#else
        SWELL_FillDialogBackground(dc,&area,0);
#endif
        return;
    }
    int line=mix(13);
    fill(dc,area,pane.bg);
    if(showMetadata)metadata.paint(h,dc,pane.bg,pane.fg);
    else for(int i=0;i<int(gallery.tiles.size());++i){
        auto& image=gallery.tiles[i];
        if(!image)continue;
        auto dest=gallery.imageRect(i);
        if(dest.bottom<=view().header || dest.top>=area.bottom)continue;
#ifdef __linux__
        covers::paint(dc,*image,dest,view().header);
#else
        covers::paint(dc,*image,dest);
#endif
    }
    fill(dc,{0,0,area.right,1},line);
    fill(dc,{0,0,1,area.bottom},line);
    fill(dc,{area.right-1,0,area.right,area.bottom},line);
    fill(dc,{0,area.bottom-1,area.right,area.bottom},line);
#ifndef _WIN32
    if(view().limit)fill(dc,view().thumb(),mix(45));
#endif
}
void scrollTo(int pos){
    auto& page=view();
    pos=std::clamp(pos,0,page.limit);
    if(pos==page.offset)return;
    page.offset=pos;
    if(showMetadata){
        page.extent(pane.panel,page.height+page.limit);
        InvalidateRect(pane.panel,nullptr,FALSE);
    }else gallery.geometry(pane.panel);
}
void buttonState(){
#ifdef _WIN32
    auto selected=showMetadata?pane.meta:pane.art;
    if(!(SendMessage(selected,BM_GETSTATE,0,0)&BST_PUSHED))
        SendMessage(selected,BM_SETSTATE,TRUE,0);
#else
    EnableWindow(pane.meta,!showMetadata);
    EnableWindow(pane.art,showMetadata);
#endif
}
void resizePage(){
    if(showMetadata)metadata.resize(pane.panel);
    else gallery.geometry(pane.panel);
}
void switchPage(bool next){
    if(showMetadata==next)return;
    showMetadata=next;
    if(save)save("Requiem",pageKey,next?"1":"0",true);
    if(next)gallery.activate(false);
    else metadata.hide();
    pane.pressed.clear();
#ifdef _WIN32
    SendMessage(next?pane.art:pane.meta,BM_SETSTATE,FALSE,0);
#endif
    buttonState();
    resizePage();
}
int hit(int x,int y){
    return showMetadata?metadata.hit(x,y):gallery.hit(x,y);
}
void endDrag(){
    if(!pane.dragging)return;
    pane.dragging=false;
#ifdef _WIN32
    // Replay updates (for example playback progress) deferred by the drag.
    if(dragBuffer.needsRefresh && IsWindow(pane.list))InvalidateRect(pane.list,nullptr,FALSE);
    dragBuffer.clear();
#endif
    if(save)save("Requiem",widthKey,std::to_string(preferred).c_str(),true);
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){
        RECT area{};
        GetClientRect(h,&area);
        paint(h,HDC(w),area);
        return 0;
    }
    if(msg==WM_VSCROLL && h==pane.panel){
        SCROLLINFO si{sizeof(si),SIF_TRACKPOS};
        GetScrollInfo(h,SB_VERT,&si);
        switch(LOWORD(w)){
            case SB_LINEUP:scrollTo(view().offset-40);break;
            case SB_LINEDOWN:scrollTo(view().offset+40);break;
            case SB_PAGEUP:scrollTo(view().offset-view().height);break;
            case SB_PAGEDOWN:scrollTo(view().offset+view().height);break;
            case SB_TOP:scrollTo(0);break;
            case SB_BOTTOM:scrollTo(view().limit);break;
            case SB_THUMBPOSITION:case SB_THUMBTRACK:scrollTo(si.nTrackPos);break;
        }
        return 0;
    }
#else
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
#endif
    if(h==pane.tabs && msg==WM_COMMAND){
        if(LOWORD(w)==metaId || LOWORD(w)==artId)switchPage(LOWORD(w)==metaId);
        return 0;
    }
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        RECT area{};
        GetClientRect(h,&area);
#ifdef _WIN32
        auto buffer=CreateCompatibleDC(dc);
        auto bitmap=CreateCompatibleBitmap(dc,area.right,area.bottom);
        if(buffer && bitmap){
            auto old=SelectObject(buffer,bitmap);
            paint(h,buffer,area);
            BitBlt(dc,0,0,area.right,area.bottom,buffer,0,0,SRCCOPY);
            SelectObject(buffer,old);
        }else paint(h,dc,area);
        if(bitmap)DeleteObject(bitmap);
        if(buffer)DeleteDC(buffer);
#else
        if(dc)paint(h,dc,area);
#endif
        EndPaint(h,&ps);
        return 0;
    }
    if(msg==WM_MOUSEWHEEL){
        int delta=short(HIWORD(w));
        if(delta)scrollTo(view().offset-(delta>0?1:-1)*std::max(1,std::abs(delta)/2));
        return 0;
    }
    if(h==pane.split){
        if(msg==WM_SETCURSOR){
            SetCursor(LoadCursor(nullptr,IDC_SIZEWE));return TRUE;
        }
        if(msg==WM_LBUTTONDOWN){
            pane.anchor=GET_X_LPARAM(l);
            pane.dragging=true;
            gallery.activate(false);
            SetCapture(h);
            return 0;
        }
        if(msg==WM_MOUSEMOVE && pane.dragging){
            int delta=GET_X_LPARAM(l)-pane.anchor;
            int maximum=pane.right-bounds(pane.list).left-divider-minListWidth;
            preferred=std::clamp(pane.right-pane.inset-divider-delta,0,std::max(0,maximum));
            // Like the shortcut tree, leave only the draggable edge at the stop.
            if(preferred<divider)preferred=0;
            relayout();
            return 0;
        }
    }
#ifndef _WIN32
    if(h==pane.panel && view().limit){
        int y=GET_Y_LPARAM(l);
        auto thumb=view().thumb();
        if(msg==WM_LBUTTONDOWN && GET_X_LPARAM(l)>=frame+view().width && y>=view().header){
            if(y<thumb.top)scrollTo(view().offset-view().height);
            else if(y>=thumb.bottom)scrollTo(view().offset+view().height);
            else {pane.thumbGrab=y-thumb.top;SetCapture(h);}
            return 0;
        }
        if(msg==WM_MOUSEMOVE && pane.thumbGrab>=0){
            int range=std::max(1,int(view().height-thumb.bottom+thumb.top));
            int pos=std::clamp(y-pane.thumbGrab-view().header,0,range);
            scrollTo(int(double(pos)*view().limit/range));
            return 0;
        }
    }
#endif
    if(h==pane.panel && msg==WM_SETCURSOR){
        POINT p{};
        GetCursorPos(&p);
        ScreenToClient(h,&p);
        if(hit(p.x,p.y)>=0){
            SetCursor(LoadCursor(nullptr,IDC_HAND));
            return TRUE;
        }
    }
    if(h==pane.panel && msg==WM_LBUTTONDOWN){
        int i=hit(GET_X_LPARAM(l),GET_Y_LPARAM(l));
        if(i>=0){
            if(showMetadata)metadata.pressed=i;
            else pane.pressed=gallery.visible[i].path;
            SetCapture(h);
        }
        return 0;
    }
    if(msg==WM_LBUTTONUP || msg==WM_CAPTURECHANGED){
        int field=-1;
        if(h==pane.panel && showMetadata && msg==WM_LBUTTONUP && metadata.pressed>=0 &&
           metadata.hit(GET_X_LPARAM(l),GET_Y_LPARAM(l))==metadata.pressed)field=metadata.pressed;
        metadata.pressed=-1;
        std::wstring target;
        if(h==pane.panel && msg==WM_LBUTTONUP && !pane.pressed.empty()){
            int i=gallery.hit(GET_X_LPARAM(l),GET_Y_LPARAM(l));
            if(i>=0 && pane.pressed==gallery.visible[i].path)target=std::move(pane.pressed);
        }
        pane.pressed.clear();
        endDrag();
#ifndef _WIN32
        pane.thumbGrab=-1;
#endif
        if(msg==WM_LBUTTONUP && GetCapture()==h)ReleaseCapture();
        if(field>=0)metadata.click(pane.owner,field);
        if(!target.empty())preview_path::openContainingFolder(pane.owner,target);
        return 0;
    }
#ifdef _WIN32
    return DefSubclassProc(h,msg,w,l);
#else
    return DefWindowProc(h,msg,w,l);
#endif
}

HWND create(int id){
#ifdef _WIN32
    auto style=WS_CHILD|SS_NOTIFY|WS_CLIPSIBLINGS;
    if(id==panelId)style|=WS_VSCROLL;
    if(id==tabId)style|=WS_CLIPCHILDREN;
    auto h=CreateWindowExW(0,L"Static",L"",style,0,0,0,0,pane.owner,HMENU(INT_PTR(id)),nullptr,nullptr);
    if(h && !SetWindowSubclass(h,proc,1,0)){DestroyWindow(h);return nullptr;}
#else
    auto h=SWELL_CreateDialog(nullptr,nullptr,pane.owner,(DLGPROC)proc,0);
    if(h)SetWindowLong(h,GWL_ID,id);
#endif
    return h;
}
bool createTabs(){
    pane.tabs=create(tabId);
    if(!pane.tabs)return false;
#ifdef _WIN32
    auto button=[](const wchar_t* name,int id){
        auto h=CreateWindowExW(0,L"Button",name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
            0,0,1,1,pane.tabs,HMENU(INT_PTR(id)),nullptr,nullptr);
        auto font=SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0);
        SendMessage(h,WM_SETFONT,font?font:LRESULT(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        return h;
    };
    pane.meta=button(L"Metadata",metaId);
    pane.art=button(L"Artwork",artId);
#else
    SWELL_MakeSetCurParms(1,1,0,0,pane.tabs,false,false);
    pane.meta=SWELL_MakeButton(0,"Metadata",metaId,0,0,90,24,0);
    pane.art=SWELL_MakeButton(0,"Artwork",artId,90,0,90,24,0);
#endif
    return pane.meta && pane.art;
}
void sizeTabs(int width,int bar,int space){
    int half=width/2;
    for(auto h:{pane.meta,pane.art}){
        int left=h==pane.meta?0:half;
        SetWindowPos(h,nullptr,left,space,h==pane.meta?half:width-half,bar,
                     SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
        ShowWindow(h,SW_SHOWNA);
    }
    buttonState();
    InvalidateRect(pane.tabs,nullptr,TRUE);
}
int reserve(int width){
    int room=width-divider-minListWidth;
    if(room<0)return 0;
    return divider+(room<divider?0:std::min(preferred,room));
}
#ifdef _WIN32
// Intercept the host's full-width rectangle before the list repaints. The
// search tag bar independently adjusts the top edge of this same control.
LRESULT CALLBACK layoutProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(h==pane.list && msg==WM_PAINT && pane.dragging && !w && dragBuffer.paint(h))return 0;
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(h,layoutProc,id);
    if(!pane.arranging && h==pane.list && msg==WM_WINDOWPOSCHANGING && l){
        auto& pos=*reinterpret_cast<WINDOWPOS*>(l);
        if(!(pos.flags&SWP_NOSIZE)){
            int left=pos.flags&SWP_NOMOVE?bounds(h).left:pos.x;
            if(!pane.inset || left+pos.cx!=pane.inset){
                pane.right=left+pos.cx;
                int amount=reserve(pos.cx);
                pos.cx-=amount;
                pane.inset=amount?pane.right-amount:0;
                if(amount)pos.flags|=SWP_NOCOPYBITS;
            }
        }
    }
    auto result=DefSubclassProc(h,msg,w,l);
    if(!pane.arranging && h==pane.list && msg==WM_WINDOWPOSCHANGED)relayout();
    return result;
}
#endif
}

void init(reaper_plugin_info_t* info){
    auto get=reinterpret_cast<const char*(*)(const char*,const char*)>(info->GetFunc("GetExtState"));
    save=reinterpret_cast<decltype(save)>(info->GetFunc("SetExtState"));
    theme=reinterpret_cast<decltype(theme)>(info->GetFunc("GetThemeColor"));
    auto stored=get?get("Requiem",shownKey):nullptr;
    shown=stored && *stored=='1';
    auto page=get?get("Requiem",pageKey):nullptr;
    showMetadata=!page || *page!='0';
    auto width=get?get("Requiem",widthKey):nullptr;
    // A saved zero means collapsed. An absent setting opens two columns.
    preferred=width?std::atoi(width):0;
    if(preferred<divider && (!width || std::strcmp(width,"0")))preferred=defaultWidth();
}
bool enabled(){return shown;}
void toggle(){
    shown=!shown;
    if(save)save("Requiem",shownKey,shown?"1":"0",true);
    if(!shown)detach();
}
void invalidateRows(){if(shown)metadata.invalid=gallery.invalid=true;}
bool dragging(){return pane.dragging;}
int fullRight(int right){
    return pane.inset && right==pane.inset?pane.right:right;
}
void relayout(){
    if(!shown || !pane.panel || !pane.split || pane.arranging || !IsWindow(pane.list))return;
    pane.arranging=true;
    auto r=bounds(pane.list);
    pane.right=fullRight(r.right);
    int amount=reserve(pane.right-r.left);
    auto search=bounds(GetDlgItem(pane.owner,1015));
    int bar=std::max(20,int(search.bottom-search.top)+2);
    int space=std::max(3,bar/7);
    int tabHeight=bar+2*space;
    bool showSplit=amount && r.bottom-r.top>tabHeight && IsWindowVisible(pane.list);
    bool showPage=showSplit && amount>divider;
    pane.inset=showSplit?pane.right-amount:0;
    r.right=showSplit?pane.inset:pane.right;
    if(showSplit){
        RECT tabs{r.right+divider,r.top,pane.right,r.top+tabHeight};
        RECT panel{tabs.left,tabs.bottom,pane.right,r.bottom};
        RECT split{r.right,r.top,panel.left,r.bottom};
        auto old=bounds(pane.panel),oldTabs=bounds(pane.tabs);
#ifdef _WIN32
        bool moving=pane.dragging && bounds(pane.split).left!=split.left;
        if(moving && !dragBuffer.dc)dragBuffer.prepare(pane.right-r.left-divider);
        if(!moving || !moveDivider(r,split,panel,tabs))
#endif
        {
            place(pane.list,r);
            place(pane.split,split);
            place(pane.panel,panel);
            place(pane.tabs,tabs);
        }
        if(showPage && (oldTabs.right-oldTabs.left!=tabs.right-tabs.left || oldTabs.bottom-oldTabs.top!=tabHeight))
            sizeTabs(tabs.right-tabs.left,bar,space);
        if(showPage && (old.right-old.left!=panel.right-panel.left || old.bottom-old.top!=panel.bottom-panel.top))
            resizePage();
#ifdef _WIN32
        // WM_MOUSEMOVE can starve WM_PAINT during a continuous drag.
        // Flush only the affected controls, including the native list header.
        if(moving){
            RedrawWindow(pane.list,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME|RDW_UPDATENOW|RDW_ALLCHILDREN);
            RedrawWindow(pane.tabs,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
            RedrawWindow(pane.split,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
            RedrawWindow(pane.panel,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME|RDW_UPDATENOW);
        }
#endif
    }else if(r.right>r.left && r.bottom>r.top)place(pane.list,r);
    auto show=[](HWND h,bool visible){
        if(bool(IsWindowVisible(h))!=visible)ShowWindow(h,visible?SW_SHOWNA:SW_HIDE);
    };
    show(pane.split,showSplit);
    show(pane.panel,showPage);
    show(pane.tabs,showPage);
    pane.arranging=false;
}
void update(HWND owner,HWND list,requiem::RowResolver& rows){
    if(!shown)return;
    if(pane.owner!=owner || pane.list!=list)detach();
    if(!pane.panel){
        pane.owner=owner;pane.list=list;
        pane.panel=create(panelId);
        pane.split=create(splitId);
        if(!pane.panel || !pane.split || !createTabs()){detach();return;}
#ifdef _WIN32
        SetWindowSubclass(list,layoutProc,panelId,0);
#endif
    }
    colors();
    relayout();
    bool visible=pane.inset && !pane.dragging && IsWindowVisible(pane.panel);
    gallery.activate(visible && !showMetadata);
    if(visible){
        buttonState();
        if(showMetadata)metadata.update(pane.panel,list,rows);
    }
    if(!gallery.active)return;
    if(gallery.scan(list,rows))gallery.geometry(pane.panel,true);
    else if(gallery.refresh())InvalidateRect(pane.panel,nullptr,FALSE);
}
void detach(){
    if(!pane.owner)return;
    pane.arranging=true;
    gallery.activate(false);
#ifdef _WIN32
    dragBuffer.clear();
    if(IsWindow(pane.list))RemoveWindowSubclass(pane.list,layoutProc,panelId);
#endif
    for(auto h:{pane.panel,pane.split,pane.tabs})if(h && IsWindow(h))DestroyWindow(h);
    if(pane.inset && IsWindow(pane.list)){
        auto r=bounds(pane.list);
        r.right=fullRight(r.right);
        place(pane.list,r);
    }
    metadata.hide();
    gallery.reset();
    gallery=Gallery{};
    pane=Pane{};
}
}
