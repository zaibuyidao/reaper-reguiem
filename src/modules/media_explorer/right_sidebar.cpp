#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#endif
#include "right_sidebar.hpp"
#include "sidebar_tabs.hpp"
#include "metadata_panel.hpp"
#include "artwork.hpp"
#include "artwork_index.hpp"
#include "artwork_menu.hpp"
#include "rows.hpp"
#include "preview_io.hpp"
#include "search_filter.hpp"
#include "search_tags.hpp"
#include "preview_path.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <unordered_set>

namespace media::right_sidebar {
namespace {
using Clock=std::chrono::steady_clock;
constexpr char shownKey[]="ShowRightSidebar",widthKey[]="RightSidebarWidth";
constexpr char expandedWidthKey[]="RightSidebarExpandedWidth";
constexpr int panelId=0x72e0,splitId=panelId+1,divider=5,frame=1;
constexpr int minListWidth=140;
constexpr int tabId=panelId+2,pagesId=tabId+1;
constexpr char pageKey[]="RightSidebarPage";
constexpr int cell=160,gap=5,pitch=cell+gap;
bool shown{},showMetadata{};
MetadataPanel metadata;
int preferred{},expandedWidth{};
void (*save)(const char*,const char*,const char*,bool){};
int (*theme)(const char*,int){};
int (*listTop)(int){};
void (*listResized)(int){};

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

// Session decisions belong to the database, not to a particular window,
// filter, tab or shortcut label. Closing Media Explorer must not forget Later.
std::unordered_set<covers::Key> prompted;
constexpr int buildId=pagesId+1,footerHeight=24;
struct Gallery : Viewport {
    std::filesystem::path pending;
    bool needsConsent{},updating{};
    int processed{};
    std::string status;
    Clock::time_point promptAfter{},nextProgress{};

    std::vector<covers::Track> paths;
    std::vector<covers::Picture> tiles;
    std::vector<covers::Track> visible;
    std::shared_ptr<const covers::Catalog> catalog,building;
    std::unique_ptr<covers::Order> plan;
    bool waiting{},restoring{},needsIndex{},replacing{},done{};
    std::vector<covers::Track> staged;
    covers::View view;
    std::wstring query,location;
    uint64_t version{},refreshId{};
    Clock::time_point nextCheck{};
    int count=-1,next{},first{},columns=1;
    bool invalid=true,active=false;
    void activate(bool show){
        if(active==show)return;
        active=show;
        covers::setGalleryActive(show);
    }

    void reset(bool keep=false){
        covers::resetGallery();
        plan.reset();
        pending.clear();
        needsConsent=updating=false;
        processed=0;
        nextProgress={};
        waiting=restoring=needsIndex=done=false;
        replacing=keep;
        staged.clear();
        building.reset();
        next=0;
        if(keep){covers::galleryViewport(visible);return;}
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
        if(invalid || n!=count || now>=nextCheck || rows.indexPending() || rows.indexVersion()!=version){
            rows.refresh();
            auto filter=search_tags::galleryFilter();
            if(filter.empty())filter=rows.search();
            auto dir=rows.location();
            // A temporary result list needs only visible covers, never an
            // artwork index or a prompt for a new permanent database.
            auto db=search_tags::hasResultView()?covers::DatabaseStamp{}:rows.artworkDatabase();
            auto key=orderKey(list);
            bool same=location==dir && filter==query && key==view.sort;
            bool check=invalid || n!=count || version!=rows.indexVersion() || !same;
            auto sample=check || !view.sample?rows.artworkSample(n):view.sample;
            auto generation=covers::indexGeneration(db.scope);
            if(!same || count!=n || !(db==view.database) || sample!=view.sample ||
               refreshId!=generation || (invalid && !db.scope)){
                bool keep=same && db.scope && db.scope==view.database.scope && filter.empty() && !paths.empty() && n;
                reset(keep);
                changed=!keep;
                count=n;
                location=std::move(dir);
                query=std::move(filter);
                view={db,key,sample,n};
                refreshId=generation;
                restoring=db.scope!=0;
                if(restoring){
                    auto request=view;
                    if(!query.empty() || !n)request.sample=0;
                    covers::restoreGallery(request);
                }
                needsIndex=true;
            }
            invalid=false;
            version=rows.indexVersion();
            nextCheck=now+std::chrono::milliseconds(250);
        }
        if(done)return changed;
        if(restoring){
            auto saved=covers::takeRestoredGallery();
            if(!saved)return changed;
            restoring=false;
            needsConsent=saved->needsConsent;
            updating=saved->updating && query.empty();
            if(saved->exact || !saved->paths.empty()){
                paths=std::move(saved->paths);
                catalog.reset();
                replacing=!saved->exact;
                changed=true;
            }
            if(saved->exact){done=true;return true;}
            if(changed)return true; // Queue visible thumbnails before reconciling the file order.
        }
        if(needsConsent){
            // Do not enqueue even a single media read for a new database
            // until the user opts in. Folder browsing is unaffected.
            auto current=rows.artworkCatalog();
            if(!current || current->scope!=view.database.scope || !current->size())return changed;
            if(pending.empty()){
                pending=current->sourceFile;
                promptAfter=now+std::chrono::milliseconds(300);
            }
            if(!covers::indexing(current->scope)){
                // A cancelled scan never published a gallery. Keep the
                // file records for a retry but remove the unfinished grid.
                if(!paths.empty() && refreshId==covers::indexGeneration(current->scope)){
                    paths.clear();
                    return true;
                }
            }else if(query.empty()){
                auto batch=covers::indexPreview(current->scope,paths.size());
                for(auto& t:batch)paths.push_back({audition::decode(t.path.c_str()),t.id,t.art});
                if(!batch.empty())return true;
            }
            return changed;
        }
        if(needsIndex){
            if(covers::indexing(view.database.scope))return changed;
            if(refreshId!=covers::indexGeneration(view.database.scope)){invalid=true;return changed;}
            auto current=rows.artworkCatalog();
            if(!current && !search_tags::absolutePath(location))return changed;
            bool full=current && current->size()==count && query.empty();
            covers::beginGallery(current,full,view);
            if(!count)covers::scanGallery({},true);
            if(replacing)building=current;
            else catalog=current;
            needsIndex=false;
            waiting=true;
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
                covers::replayOrder(std::move(plan));
            }
            waiting=false;
            plan.reset();
        }
        if(next<count && covers::galleryHasRoom()){
            std::vector<covers::Track> batch;
            int end=std::min(next+512,count);
            do{
                covers::Track track;
                track.path=rows.path(next++,&track.id);
                if(!track.path.empty())batch.push_back(std::move(track));
            }while(next<end && Clock::now()<until);
            covers::scanGallery(std::move(batch),next==count);
        }
        auto results=covers::takeGallery(done,processed);
        auto& destination=replacing?staged:paths;
        for(auto& path:results)destination.push_back(std::move(path));
        if(replacing){
            if(!done)return changed;
            paths.swap(staged);
            staged.clear();
            catalog=std::move(building);
            replacing=false;
            return true;
        }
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
        if(!status.empty())height=std::max(1,height-footerHeight);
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
        auto resolve=[&](covers::Track& item){
            if(item.index<0)return;
            auto path=catalog->file(item.index).path;
            item.path=audition::decode(std::string(path).c_str());
        };
        for(auto& item:visible)resolve(item);
        auto upcoming=visible;
        // Visible tiles have priority, then one adjacent row in each direction.
        for(int i=last;i<std::min(last+columns,int(paths.size()));++i)upcoming.push_back(paths[i]);
        for(int i=std::max(0,first-columns);i<first;++i)upcoming.push_back(paths[i]);
        for(auto i=visible.size();i<upcoming.size();++i)resolve(upcoming[i]);
        covers::galleryViewport(upcoming);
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
    SCROLLINFO old{sizeof(old),SIF_RANGE|SIF_PAGE|SIF_POS};
    if(GetScrollInfo(panel,SB_VERT,&old) && old.nMax==si.nMax && old.nPage==si.nPage){
        if(old.nPos==si.nPos)return;
        si.fMask=SIF_POS;
    }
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
    HWND owner{},list{},panel{},split{},tabs{},pages{},build{};
    int right{},inset{},anchor{},bg=-1,fg=-1,back=-1;
    int buttonAreaW{},buttonAreaH{};
    bool arranging{},dragging{};
    std::wstring pressed;
#ifndef _WIN32
    int thumbGrab=-1;
#endif
} pane;

int maximumWidth(int available){
    // REAPER caps the shortcut tree at half the full Explorer client width.
    // Leave room for the list as well when both sidebars are open.
    RECT client{};
    GetClientRect(pane.owner,&client);
    return std::min(int(client.right)/2,available-divider-minListWidth);
}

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
    SetWindowTheme(pane.panel,GetGValue(bg)<128?L"DarkMode_Explorer":L"Explorer",nullptr);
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
void paintProgress(HDC dc,RECT area){
    RECT bar{frame,std::max(frame,int(area.bottom)-frame-footerHeight),area.right-frame,area.bottom-frame};
    fill(dc,bar,pane.bg);
    fill(dc,{bar.left,bar.top,bar.right,bar.top+1},mix(13));
    bar.left+=gap;bar.right-=gap;
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,pane.fg);
    int flags=DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX;
#ifdef _WIN32
    auto font=SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0);
    auto old=SelectObject(dc,font?HFONT(font):GetStockObject(DEFAULT_GUI_FONT));
    DrawTextA(dc,gallery.status.c_str(),-1,&bar,flags);
    if(old)SelectObject(dc,old);
#else
    DrawText(dc,gallery.status.c_str(),-1,&bar,flags);
#endif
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
    if(!showMetadata && !gallery.status.empty())paintProgress(dc,area);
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
void resizePage(){
    if(showMetadata)metadata.resize(pane.panel);
    else gallery.geometry(pane.panel);
}
void switchPage(bool next){
    if(showMetadata==next)return;
    showMetadata=next;
    if(pane.build)ShowWindow(pane.build,SW_HIDE);
    if(save)save("Requiem",pageKey,next?"1":"0",true);
    if(next)gallery.activate(false);
    else metadata.hide();
    pane.pressed.clear();
    resizePage();
}
int hit(int x,int y){
    return showMetadata?metadata.hit(x,y):gallery.hit(x,y);
}
void saveWidth(){
    // Remember the last completed resize, not the narrow steps on the way to zero.
    if(preferred)expandedWidth=preferred;
    if(!save)return;
    if(!preferred)save("Requiem",expandedWidthKey,std::to_string(expandedWidth).c_str(),true);
    save("Requiem",widthKey,std::to_string(preferred).c_str(),true);
}
void endDrag(){
    if(!pane.dragging)return;
    pane.dragging=false;
#ifdef _WIN32
    // Replay updates (for example playback progress) deferred by the drag.
    if(dragBuffer.needsRefresh && IsWindow(pane.list))InvalidateRect(pane.list,nullptr,FALSE);
    dragBuffer.clear();
#endif
    saveWidth();
}
#ifdef _WIN32
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(msg==WM_PRINTCLIENT){
        RECT area{};
        GetClientRect(h,&area);
        paint(h,HDC(w),area);
        return 0;
    }
    // SS_NOTIFY returns HTCLIENT even over the non-client scroll bar.
    // Keep the host's themed bar, but let Windows hit-test and track it.
    if(h==pane.panel && (msg==WM_NCHITTEST || msg==WM_NCLBUTTONDOWN))
        return DefWindowProcW(h,msg,w,l);
    if(msg==WM_VSCROLL && h==pane.panel){
        SCROLLINFO si{sizeof(si),SIF_TRACKPOS};
        // WM_VSCROLL only carries the low 16 bits. Use the full native
        // track position for galleries taller than 65535 pixels.
        if(!GetScrollInfo(h,SB_VERT,&si) || LOWORD(si.nTrackPos)!=HIWORD(w))
            si.nTrackPos=HIWORD(w);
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
    if(h==pane.panel && msg==WM_COMMAND && LOWORD(w)==buildId && !showMetadata && !gallery.pending.empty()){
        ShowWindow(pane.build,SW_HIDE);
        artwork_menu::buildIndex(pane.owner,gallery.pending);
        return 0;
    }
    if(h==pane.tabs && msg==WM_NOTIFY && sidebar_tabs::changed(pane.pages,l)){
        switchPage(TabCtrl_GetCurSel(pane.pages)==0);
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
        if(msg==WM_LBUTTONDBLCLK){
            endDrag();
            if(GetCapture()==h)ReleaseCapture();
            preferred=preferred?0:expandedWidth;
            saveWidth();
            relayout();
            return 0;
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
            int maximum=maximumWidth(pane.right-bounds(pane.list).left);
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
#ifdef _WIN32
        if(!pane.dragging && metadata.pressed<0 && pane.pressed.empty())
            return DefSubclassProc(h,msg,w,l);
#endif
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
    if(id==panelId)style|=WS_VSCROLL|WS_CLIPCHILDREN;
    if(id==tabId)style|=WS_CLIPCHILDREN;
    auto h=CreateWindowExW(0,L"Static",L"",style,0,0,0,0,pane.owner,HMENU(INT_PTR(id)),nullptr,nullptr);
    if(h && !SetWindowSubclass(h,proc,1,0)){DestroyWindow(h);return nullptr;}
#else
    auto h=SWELL_CreateDialog(nullptr,nullptr,pane.owner,(DLGPROC)proc,0);
    if(h)SetWindowLong(h,GWL_ID,id);
#endif
    return h;
}
void buildButton(bool visible){
    if(!visible){
        if(pane.build && IsWindowVisible(pane.build))ShowWindow(pane.build,SW_HIDE);
        return;
    }
    if(!pane.build){
#ifdef _WIN32
        pane.build=CreateWindowExW(0,L"Button",L"Build index",WS_CHILD|WS_TABSTOP|BS_PUSHBUTTON,
            0,0,0,0,pane.panel,HMENU(INT_PTR(buildId)),nullptr,nullptr);
        SendMessage(pane.build,WM_SETFONT,SendMessage(GetDlgItem(pane.owner,1015),WM_GETFONT,0,0),FALSE);
#else
        SWELL_MakeSetCurParms(1,1,0,0,pane.panel,false,false);
        pane.build=SWELL_MakeButton(0,"Build index",buildId,0,0,104,25,0);
#endif
    }
    RECT r{};
    GetClientRect(pane.panel,&r);
    if(!pane.build)return;
    if(r.right!=pane.buttonAreaW || r.bottom!=pane.buttonAreaH){
        pane.buttonAreaW=r.right;
        pane.buttonAreaH=r.bottom;
        int width=std::clamp(int(r.right)-10,1,110);
        SetWindowPos(pane.build,nullptr,(r.right-width)/2,std::max(1,int(r.bottom-26)/2),
                     width,26,SWP_NOACTIVATE|SWP_NOZORDER);
    }
    if(!IsWindowVisible(pane.build))ShowWindow(pane.build,SW_SHOWNA);
}
std::string progressText(int position,int total,bool paused){
    std::string text=paused?"Paused":"Indexing artwork...";
    if(total<=0)return text;
    auto number=[](int n){
        auto value=std::to_string(n);
        for(int i=int(value.size())-3;i>0;i-=3)value.insert(i,",");
        return value;
    };
    int tenth=int(1000LL*std::min(position,total)/total);
    auto percent=std::to_string(tenth/10)+"."+std::to_string(tenth%10)+"%";
    if(gallery.width<155)return (paused?"Paused ":"Indexing ")+percent;
    if(gallery.width<300)return text+" "+percent;
    return text+" "+number(position)+" / "+number(total)+" ("+percent+")";
}
bool indexControls(){
    auto now=Clock::now();
    if(now<gallery.nextProgress)return false;
    gallery.nextProgress=now+std::chrono::milliseconds(100);
    auto scope=gallery.view.database.scope;
    bool busy=covers::indexing(scope);
    auto job=covers::indexProgress();
    bool pending=!gallery.pending.empty() && gallery.refreshId==covers::indexGeneration(scope);
    if(pending && busy)prompted.insert(scope);
    bool offer=pending && !job.active;
    if(offer && !prompted.count(scope) && now>=gallery.promptAfter){
        prompted.insert(scope);
        auto owner=pane.owner;
        auto file=gallery.pending;
        bool build=artwork_menu::confirmIndex(owner);
        if(pane.owner!=owner || gallery.pending!=file || !gallery.active)return false;
        if(build && !covers::indexProgress().active){
            artwork_menu::buildIndex(owner,file);
            offer=false;
        }
    }
    buildButton(offer && prompted.count(scope));
    std::string status;
    if(busy)status=progressText(job.processed,job.files,job.paused);
    else if(pending && job.active)status="Waiting for indexing...";
    else if(gallery.updating && !gallery.done)status=progressText(gallery.processed,gallery.count,false);
    if(status==gallery.status)return false;
    bool resize=status.empty()!=gallery.status.empty();
    gallery.status=std::move(status);
    InvalidateRect(pane.panel,nullptr,FALSE);
    return resize;
}
bool createTabs(){
    pane.tabs=create(tabId);
    if(!pane.tabs)return false;
    pane.pages=sidebar_tabs::create(pane.tabs,pagesId,"Metadata","Artwork",!showMetadata);
    return pane.pages!=nullptr;
}
void sizeTabs(int width,int bar,int space){
    SetWindowPos(pane.pages,nullptr,0,space,width,bar,
                 SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
    ShowWindow(pane.pages,SW_SHOWNA);
    InvalidateRect(pane.tabs,nullptr,TRUE);
}
int reserve(int width){
    int room=maximumWidth(width);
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
    expandedWidth=preferred;
    if(!expandedWidth){
        auto previous=get?get("Requiem",expandedWidthKey):nullptr;
        expandedWidth=previous?std::atoi(previous):0;
        if(expandedWidth<divider)expandedWidth=defaultWidth();
    }
}
bool enabled(){return shown;}
void setListLayout(int (*top)(int),void (*resized)(int)){
    listTop=top;
    listResized=resized;
}
bool metadataPage(){return showMetadata;}
void restorePage(bool next){
    if(!pane.pages){showMetadata=next;return;}
    TabCtrl_SetCurSel(pane.pages,next?0:1);
    switchPage(next);
}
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
        int top=listTop?listTop(r.top):r.top;
        RECT tabs{r.right+divider,top,pane.right,top+tabHeight};
        RECT panel{tabs.left,tabs.bottom,pane.right,r.bottom};
        RECT split{r.right,top,panel.left,r.bottom};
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
    if(listResized)listResized(r.right);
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
    if(visible && showMetadata)metadata.update(pane.panel,list,rows);
    if(!gallery.active)return;
    bool changed=gallery.scan(list,rows);
    bool resize=indexControls();
    if(!pane.panel || !gallery.active)return;
    if(resize || changed)gallery.geometry(pane.panel,!resize);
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
        if(listResized)listResized(r.right);
    }
    metadata.hide();
    gallery.reset();
    gallery=Gallery{};
    pane=Pane{};
}
}
