#include "views.hpp"
#ifdef REQUIEM_ENABLE_EXPLORER_FRAME
#include "modules/explorer_frame/explorer_frame.hpp"
#endif
#include "preview_panel.hpp"
#include "preview_path.hpp"
#include "search_tags.hpp"
#include "search_translation.hpp"
#include "ai_sound_search.hpp"
#include "sidebar.hpp"
#include "saved_searches.hpp"
#include "browser_tabs.hpp"
#include "right_sidebar.hpp"
#include "ucs_menu.hpp"
#include "artwork_menu.hpp"
#include "similarity.hpp"
#include "columns.hpp"
#include "sizes.hpp"
#include "preview_io.hpp"
#include "rows.hpp"
#include "files.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>

namespace media {
namespace {
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
HWND explorer{}, list{}, wave{};
WNDPROC parentProc{},waveProc{};
HMENU bar{},popup{};
int& column=waveform.index;
const char* (*read)(const char*,const char*);
void (*write)(const char*,const char*,const char*,bool);
int (*theme)(const char*,int);
int (*toggle)(int,int);
std::wstring resources;
bool skip=true,segments{},fromHead=true,reversed{},paused{},changing{};
unsigned gapIndex{},thresholdIndex{};
requiem::RowResolver rows;
requiem::PeakCache peaks;
std::vector<std::pair<int,std::wstring>> visible;
std::optional<audition::Cursor> cursor;
std::wstring source;
silence::Result analysis;
struct Press { int x,y; WPARAM keys; std::optional<silence::Span> span; bool discarded{}; };
std::optional<Press> press;
Clock::time_point scanned{},lastRows{};

const char* setting(const char* key) { const char* v=read("Requiem",key);return v?v:""; }
void save(const char* key,int value) {write("Requiem",key,std::to_string(value).c_str(),true);}
int color(const char* key,int fallback) {
    int c=theme?theme(key,0):-1;
    return c<0?fallback:c;
}
int count(){return Header_GetItemCount(ListView_GetHeader(list));}
bool ours(const ExtraColumn& c) {
    if(c.index<0 || c.index>=count())return false;
    char text[64]{};
    LVCOLUMN col{};col.mask=LVCF_TEXT;col.pszText=text;col.cchTextMax=64;
    ListView_GetColumn(list,c.index,&col);
    return !strcmp(text,c.name);
}
void remember() {
    std::vector<int> order(count());
    if(order.empty() || !ListView_GetColumnOrderArray(list,int(order.size()),order.data()))return;
    for(auto entry:listColumns)if(ours(*entry)) {
        auto& c=*entry;
        int width=ListView_GetColumnWidth(list,c.index);
        if(width>=16 && width<=1600 && width!=c.width)save(c.widthKey,c.width=width);
        int pos=columnPosition(order,c.index);
        if(pos>=0 && pos<int(order.size()) && pos!=c.lastPosition)save(c.orderKey,c.position=c.lastPosition=pos);
    }
}
void removeColumns(){
    if(list && IsWindow(list) && anyColumn()) {
        remember();
        for(int i=count()-1;i>=0;--i)
            if(auto c=extensionAt(i);c && ours(*c)){c->index=-1;ListView_DeleteColumn(list,i);}
        InvalidateRect(list,nullptr,FALSE);
    }
    for(auto c:listColumns)c->index=c->lastPosition=-1;
    if(waveform.hidden)waveformMasks.clear();
    visible.clear();peaks.setVisible({});covers::visible({});
}
void ensureColumns() {
    if(changing)return;
    if(columnsMatch(ours))return;
    changing=true;
    removeColumns();
    int n=count();
    if(n>=4 && n<512) {
        std::vector<int> order(n);
        if(ListView_GetColumnOrderArray(list,n,order.data())) {
            for(auto* c:insertionOrder())if(!c->hidden){
                order.push_back(n);
                columnOrder(order,std::min(c->position,n));
                LVCOLUMN col{};
                col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;
                col.pszText=const_cast<char*>(c->name);col.cx=c->width;
                c->index=n;
                ListView_InsertColumn(list,n,&col);
                if(!ours(*c)){c->index=-1;order.pop_back();break;}
                ++n;
            }
            if(anyColumn() && ListView_SetColumnOrderArray(list,n,order.data()))
                for(auto c:listColumns)if(c->index>=0)c->lastPosition=columnPosition(order,c->index);
            InvalidateRect(list,nullptr,FALSE);
        }
    }
    changing=false;lastRows={};
}
void refreshRows() {
    if(!anyColumn() || changing)return;
    rows.refresh();
    int start=std::max(0,ListView_GetTopIndex(list)-2);
    int end=std::min(ListView_GetItemCount(list),start+std::clamp(ListView_GetCountPerPage(list)+6,1,512));
    std::vector<std::pair<int,std::wstring>> next;
    std::vector<std::wstring> paths;
    for(int i=start;i<end;i++){
        auto path=rows.path(i);
        if(path.empty())continue;
        paths.push_back(path);
        next.emplace_back(i,std::move(path));
    }
    if(next!=visible) {
        visible=std::move(next);
        if(column>=0)peaks.setVisible(paths);
        if(artwork.index>=0)covers::visible(paths);
        repaint(true,false);
    }
    remember();
    lastRows=Clock::now();
}
void cancel(){
    press.reset();
    if(GetCapture()==wave)ReleaseCapture();
}
int previewBackground() {
    return color("col_mi_bg",GetSysColor(COLOR_WINDOW));
}
void refreshSource() {
    bool back=false;
    audition::Timing timing;
    auto path=audition::previewSource(explorer,back,nullptr,nullptr,preview_panel::radar()?&timing:nullptr);
    if(preview_path::enabled)preview_path::update(explorer,path);
    if(preview_panel::active())preview_panel::update(explorer,path,back,timing);
    if(skip)silence::setPreview(path);
    auto result=skip?silence::find(path):nullptr;
    bool changed=path!=source || back!=reversed || result!=analysis;
    if(press && (changed || !segments))cancel();
    if(changed) {
        source=path; reversed=back;
        analysis=result;
    }
#ifdef __APPLE__
    // The transparent Cocoa view is independent of native waveform repaints.
    static audition::PreviewLayout last;
    static int lastBackground=-1;
    audition::PreviewLayout layout;
    if(analysis && audition::previewLayout(explorer,wave,layout) &&
       (layout.origin!=last.origin || layout.width!=last.width ||
        layout.client.right!=last.client.right || layout.client.bottom!=last.client.bottom ||
        previewBackground()!=lastBackground)) {
        lastBackground=previewBackground();
        last=layout;
        changed=true;
    }
#endif
    if(changed)repaint(false,true);
}
constexpr int gapMenuIndex=int(extras.size())+6,thresholdMenuIndex=gapMenuIndex+1;
void checks(HMENU menu) {
    if(!menu)return;
    auto check=[&](unsigned id,bool v){CheckMenuItem(menu,id,v?MF_CHECKED:MF_UNCHECKED);};
    for(auto& c:extras)check(c.command,!c.hidden);
    check(previewArtworkId,preview_panel::artwork());
    check(previewRadarId,preview_panel::radar());
    check(previewPathId,preview_path::enabled);
    check(rightSidebarId,right_sidebar::enabled());
    check(searchTagsId,search_tags::enabled());
    check(enableTabsId,browser_tabs::enabled());
    check(savedSearchesId,saved_searches::enabled());
    check(fileGridId,fileGrid);
    check(toggleSilenceId,skip);
    check(toggleSegmentsId,segments);check(toggleFromStartId,fromHead);
    EnableMenuItem(menu,gapMenuIndex,MF_BYPOSITION|(skip?MF_ENABLED:MF_GRAYED));
    EnableMenuItem(menu,thresholdMenuIndex,MF_BYPOSITION|(skip?MF_ENABLED:MF_GRAYED));
    EnableMenuItem(menu,toggleSegmentsId,skip?MF_ENABLED:MF_GRAYED);
    EnableMenuItem(menu,toggleFromStartId,(skip && segments)?MF_ENABLED:MF_GRAYED);
    for(unsigned i=0;i<std::size(silenceThresholds);++i)
        CheckMenuItem(GetSubMenu(menu,thresholdMenuIndex),firstThresholdId+i,i==thresholdIndex?MF_CHECKED:MF_UNCHECKED);
    for(unsigned i=0;i<=std::size(minima);++i) {
        CheckMenuItem(GetSubMenu(menu,gapMenuIndex),firstGapId+i,i==gapIndex?MF_CHECKED:MF_UNCHECKED);
    }
}
void add(HMENU h,const char* text,UINT_PTR id,int flags=MF_STRING) {
    InsertMenu(h,GetMenuItemCount(h),MF_BYPOSITION|flags,id,text);
}
HMENU menuItems(){
    HMENU h=CreatePopupMenu(),g=CreatePopupMenu();
    HMENU thresholds=CreatePopupMenu();
    for(unsigned i=0;i<std::size(silenceThresholds);++i)
        add(thresholds,(std::to_string(silenceThresholds[i])+" dBFS").c_str(),firstThresholdId+i);
    add(g,"Any detected silence",firstGapId);
    for(unsigned i=0;i<std::size(minima);++i){
        auto label=silence::utf8(minima[i].label);
        add(g,label.c_str(),firstGapId+i+1);
    }
    for(auto& c:extras)add(h,c.menuLabel().c_str(),c.command);
    add(h,"Show artwork in preview",previewArtworkId);
    add(h,"Show radar overview in preview",previewRadarId);
    add(h,"Show preview file path",previewPathId);
    add(h,"Show right sidebar",rightSidebarId);
    add(h,nullptr,0,MF_SEPARATOR);
    add(h,"Skip silence during preview",toggleSilenceId);
    add(h,"Minimum silence to skip",UINT_PTR(g),MF_POPUP);
    add(h,"Silence threshold",UINT_PTR(thresholds),MF_POPUP);
    add(h,"Drag audio segments",toggleSegmentsId);
    add(h,"Play from segment start on click",toggleFromStartId);
    add(h,nullptr,0,MF_SEPARATOR);
    add(h,search_tags::menuLabel,searchTagsId);
    add(h,"Enable Tabs",enableTabsId);
    add(h,saved_searches::label,savedSearchesId);
    sound_search::append(h);
    similarity::append(h);
    artwork_menu::append(h);
    ucs_menu::append(h);
    add(h,"Show grid lines in file list",fileGridId);
    add(h,"Row height and text size...",sizesId);
    checks(h);
    return h;
}
void extendNativeMenu(HMENU menu) {
    if(!menu)return;
    auto index=[&](unsigned id){
        for(int i=0;i<GetMenuItemCount(menu);++i)if(GetMenuItemID(menu,i)==int(id))return i;
        return -1;
    };
    if(index(10010000)>=0 && index(10010001)>=0) {
        int pos=0;
        for(auto& c:extras) {
            if(index(c.command)<0)InsertMenu(menu,pos,MF_BYPOSITION|MF_STRING,c.command,c.name);
            CheckMenuItem(menu,c.command,c.hidden?MF_UNCHECKED:MF_CHECKED);
            ++pos;
        }
    }
    int pos=index(nativeSortImage);
#ifdef __linux__
    // Linux REAPER 7.86 may stop the sort submenu at Track # even when
    // the list has an Image column. Identify the menu by its native IDs.
    if(pos<0 && index(10070000)>=0 && index(10070001)>=0 &&
       count()>imageSubitem && !extensionAt(imageSubitem) && index(sortArtworkId)<0)
        InsertMenu(menu,index(10070000),MF_BYPOSITION|MF_STRING,sortArtworkId,"Artwork");
#endif
    if(pos>=0){
        if(index(sortArtworkId)<0)InsertMenu(menu,pos+1,MF_BYPOSITION|MF_STRING,sortArtworkId,"Artwork");
        MENUITEMINFO item{};item.cbSize=sizeof(item);item.fMask=MIIM_STATE;
        if(GetMenuItemInfo(menu,pos,TRUE,&item))
            CheckMenuItem(menu,sortArtworkId,item.fState&MF_CHECKED);
    }
}
bool action(unsigned id) {
    for(auto& c:extras)if(id==c.command){
        c.hidden=!c.hidden;save(c.visibilityKey,c.hidden);
        ensureColumns();checks(popup);repaint(true,false);return true;
    }
    if(id==fileGridId){
        fileGrid=!fileGrid;
        save(fileGridKey,fileGrid);
        checks(popup);repaint(true,false);return true;
    }
    if(id==enableTabsId){browser_tabs::toggle(explorer);checks(popup);return true;}
    if(id==savedSearchesId){sidebar::toggleSavedSearches();checks(popup);return true;}
    if(id==searchTagsId)search_tags::toggleEnabled(explorer);
    else if(id==rightSidebarId){right_sidebar::toggle();right_sidebar::update(explorer,list,rows);}
    else if(translate::command(explorer,id))return true;
    else if(sound_search::command(explorer,id))return true;
    else if(similarity::command(explorer,id))return true;
    else if(artwork_menu::command(explorer,id))return true;
    else if(ucs_menu::command(explorer,id)){ucs_menu::checks(popup);return true;}
    else if(id==sizesId){sizes::show(explorer);lastRows={};}
    else if(id==previewArtworkId || id==previewRadarId)preview_panel::toggle(id);
    else if(id==previewPathId){
        preview_path::enabled=!preview_path::enabled;
        save(previewPathKey,preview_path::enabled);
        if(!preview_path::enabled)preview_path::detach();
    }
    else if(id==sortArtworkId)rows.sortByArtwork();
    else if(id==toggleSilenceId){skip=!skip;save("SkipSilence",skip);audition::setSkipSilence(skip);}
    else if(isThresholdCommand(id)){
        if(!skip || thresholdIndex==id-firstThresholdId)return true;
        thresholdIndex=id-firstThresholdId;
        const int db=silenceThresholds[thresholdIndex];
        audition::setSilenceThreshold(db);
        save(thresholdKey,db);
    }
    else if(id==toggleSegmentsId && skip){segments=!segments;save("DragAudioSegments",segments);}
    else if(id==toggleFromStartId && skip && segments){fromHead=!fromHead;save("PlayFromSegmentStart",fromHead);}
    else if(skip && id>=firstGapId && id<=firstGapId+std::size(minima)){
        if(press)cancel();
        gapIndex=id-firstGapId;int ms=gapIndex?minima[gapIndex-1].ms:0;
        save("MinSilenceMs",ms);audition::setMinimumSilence(ms);
    } else return false;
    checks(popup);refreshSource();repaint(true,true);
    return true;
}
void show(){
    POINT pt{};GetCursorPos(&pt);
    auto menu=menuItems();
    int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pt.x,pt.y,0,explorer,nullptr);
    DestroyMenu(menu);
    if(explorer && id) action(id);
}
int optionsIndex(HMENU menu) {
    for(int i=0;menu && i<GetMenuItemCount(menu);++i){
        MENUITEMINFO mi{};char name[128]{};
        mi.cbSize=sizeof(mi);mi.fMask=MIIM_TYPE;mi.dwTypeData=name;mi.cch=sizeof(name);
        if(GetMenuItemInfo(menu,i,TRUE,&mi) && (!strcmp(name,"Options") || !strcmp(name,"&Options")))return i;
    }
    return -1;
}
void addMenu(){
    // A docked pane shares REAPER's main window. Never modify that menu.
    if(toggle(32063,40008)==1)return;
    bar=GetMenu(explorer);
    int index=optionsIndex(bar);
    if(index<0) {bar=nullptr;return;}
    popup=menuItems();
    InsertMenu(bar,index+1,MF_BYPOSITION|MF_POPUP,UINT_PTR(popup),"&Requiem");
    SWELL_SetMenuDestination(popup,explorer);
    DrawMenuBar(explorer);
}
void restore(HWND hwnd,WNDPROC old,WNDPROC replacement){
    if(old && hwnd && IsWindow(hwnd) && GetWindowLong(hwnd,GWL_WNDPROC)==LONG_PTR(replacement))
        SetWindowLong(hwnd,GWL_WNDPROC,LONG_PTR(old));
}
void detach();
LRESULT parent(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto next=parentProc;
    if(msg==WM_DESTROY){detach();return next(h,msg,w,l);}
    if(msg==WM_SIZE || msg==WM_MOVE){
        auto result=next(h,msg,w,l);
        preview_panel::relayout();
        search_tags::relayout(h);
        sidebar::relayout();
        right_sidebar::relayout();
        preview_path::relayout();
        return result;
    }
    if(msg==WM_COMMAND) {
        if(search_tags::command(w))return 0;
        if(!l && action(unsigned(w)))return 0;
        audition::observeCommand(h,LOWORD(w));
    }
#ifdef __linux__
    if(msg==WM_NOTIFY && l && sizes::paintFont()) {
        auto cd=(NMLVCUSTOMDRAW*)l;
        if(cd->nmcd.hdr.hwndFrom==list && cd->nmcd.hdr.code==NM_CUSTOMDRAW && cd->nmcd.hdc) {
            auto result=next(h,msg,w,l);
            SelectObject(cd->nmcd.hdc,sizes::paintFont());
            return result;
        }
    }
#endif
    if(msg==WM_NOTIFY && l && preview_path::syncingShortcut(*reinterpret_cast<NMHDR*>(l)))return 0;
    if(msg==WM_NOTIFY && l && ((NMHDR*)l)->hwndFrom==list && ((NMHDR*)l)->code==LVN_COLUMNCLICK)
        right_sidebar::invalidateRows();
    if(msg==WM_NOTIFY && l && (rows.readingMetadata() || browser_tabs::restoringSelection())){
        auto hdr=(NMHDR*)l;
        if(hdr->hwndFrom==list && hdr->code==LVN_ITEMCHANGED)return 0;
    }
    if(msg==WM_NOTIFY && l && anyColumn() && !changing) {
        auto hdr=(NMHDR*)l;
        if(hdr->hwndFrom==list) {
            if(similarity::handleListNotification(hdr))return 0;
            if(hdr->code==LVN_GETDISPINFO) {
                auto& item=((NMLVDISPINFO*)l)->item;
                if(extensionAt(item.iSubItem)){
                    if((item.mask&LVIF_TEXT) && item.pszText && item.cchTextMax>0)item.pszText[0]=0;
                    return 0;
                }
            }
            if(hdr->code==LVN_COLUMNCLICK) {
                if(auto c=extensionAt(((NMLISTVIEW*)l)->iSubItem)){
                    if(c==&artwork)rows.sortByArtwork();else show();
                    return 0;
                }
                visible.clear();lastRows={};
            }
        }
    }
    if(msg==WM_INITMENUPOPUP && w){
        auto menu=HMENU(w);
        if(popup && menu==sound_search::submenu(popup))return 0;
        if(popup && (menu==ucs_menu::submenu(popup) || menu==ucs_menu::languageMenu(popup))){
            ucs_menu::checks(popup);
            return 0;
        }
        if(popup && (menu==popup || menu==GetSubMenu(popup,gapMenuIndex) ||
                      menu==GetSubMenu(popup,thresholdMenuIndex))){checks(popup);return 0;}
        auto result=next(h,msg,w,l);
        extendNativeMenu(menu);
        for(int i=0;i<GetMenuItemCount(menu);++i)extendNativeMenu(GetSubMenu(menu,i));
        return result;
    }
    return next(h,msg,w,l);
}
bool commitSelection(silence::Span span){
    auto stamp=silence::fileStamp(source);
    if(!analysis || !stamp || !(analysis->stamp==*stamp))return false;
    char a[128]{},b[128]{};
    if(!GetDlgItemText(explorer,1455,a,sizeof(a)) || !GetDlgItemText(explorer,1456,b,sizeof(b)))return false;
    auto set=[&](int id,double f){
        char text[64]{};
        auto ns=std::llround(f*analysis->seconds*1e9);
        snprintf(text,sizeof(text),"%lld:%02lld.%09lld",ns/60000000000LL,ns/1000000000%60,ns%1000000000);
        SetDlgItemText(explorer,id,text);
    };
    set(1455,reversed?1-span.end:span.begin);
    set(1456,reversed?1-span.begin:span.end);
    editsChanged(explorer);
    SendMessage(explorer,WM_TIMER,300,0);
    bool back{};double begin{},end{};
    if(audition::previewSource(explorer,back,&begin,&end)==source && back==reversed &&
       std::abs(begin-span.begin)*analysis->seconds<.000001 &&
       std::abs(end-span.end)*analysis->seconds<.000001)return true;
    SetDlgItemText(explorer,1455,a);
    SetDlgItemText(explorer,1456,b);
    editsChanged(explorer);
    SendMessage(explorer,WM_TIMER,300,0);
    return false;
}
std::optional<SegmentView> segmentView(int& height){
    audition::PreviewLayout layout;
    const auto minimum=audition::activeSilenceMinimum();
    if(!analysis || !minimum || !audition::previewLayout(explorer,wave,layout))return {};
    height=std::max(0,int(layout.client.bottom)-20);
    return SegmentView{*analysis,*minimum,reversed,layout.origin,layout.width,int(layout.client.right)};
}
LRESULT preview(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto next=waveProc;
    if(msg==WM_DESTROY){detach();return next(h,msg,w,l);}
    if(msg==WM_SIZE || msg==WM_MOVE)preview_panel::relayout();
    if(msg==WM_PAINT){auto result=next(h,msg,w,l);if(analysis && h==wave)painted(h);return result;}
    if(!skip || !segments || audition::forwardingClick(h))return next(h,msg,w,l);
    int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
    if(msg==WM_LBUTTONDOWN && !(GetAsyncKeyState(VK_SHIFT)&0x8000) &&
       !(GetAsyncKeyState(VK_CONTROL)&0x8000) && !(GetAsyncKeyState(VK_MENU)&0x8000)){
        refreshSource();
        int height{};
        if(auto view=segmentView(height);view && y>=1 && y<height && x>=0 && x<view->pixels){
            const auto span=view->audioAt(x);
            SetFocus(h);press=Press{x,y,w,span};SetCapture(h);return 0;
        }
    }
    if(press){
        auto down=*press;
        if(msg==WM_CAPTURECHANGED || msg==WM_KILLFOCUS)press.reset();
        else if(msg==WM_MOUSEMOVE){
            if(down.discarded || (std::abs(x-down.x)<4 && std::abs(y-down.y)<4))return 0;
            if(!down.span){press->discarded=true;return 0;}
            cancel();
            if(!commitSelection(*down.span))return 0;
            next(h,WM_LBUTTONDOWN,down.keys,MAKELPARAM(down.x,down.y));
            return next(h,msg,w,l);
        } else if(msg==WM_LBUTTONUP){
            cancel();
            if(down.discarded)return 0;
            if(fromHead && down.span && audition::playSegment(explorer,reversed?1-down.span->end:down.span->begin))return 0;
            auto pt=MAKELPARAM(down.x,down.y);
            next(h,WM_LBUTTONDOWN,down.keys,pt);
            return next(h,WM_LBUTTONUP,w,pt);
        }
    }
    return next(h,msg,w,l);
}
void detach(){
    if(!explorer)return;
    changing=true;
    if(press)cancel();
    if(browser_tabs::enabled())browser_tabs::detach();
    sound_search::detach();
    right_sidebar::detach();
    sidebar::detach();
    search_tags::detach();
    preview_path::detach();
    preview_panel::detach();
    sizes::detach();
    restore(wave,waveProc,preview);
    restore(explorer,parentProc,parent);
    removeViews();
    if(IsWindow(explorer)){
        if(bar && popup && GetMenu(explorer)==bar)
            for(int i=0;i<GetMenuItemCount(bar);i++)if(GetSubMenu(bar,i)==popup){
                DeleteMenu(bar,i,MF_BYPOSITION);DrawMenuBar(explorer);break;
            }
    }
    waveformMasks.clear();
    removeColumns();
    explorer=list=wave=nullptr;
    popup=bar=nullptr;waveProc=parentProc=nullptr;
    source.clear();visible.clear();analysis.reset();cursor.reset();
    audition::reset();rows.reset(nullptr,nullptr,nullptr);
    changing=false;
}
BOOL child(HWND h,LPARAM out) {
    if(GetWindowLong(h,GWL_ID)!=1001)return TRUE;
    auto e=GetParent(h);
    if(!audition::valid(e) || GetDlgItem(e,1001)!=h || !IsWindowVisible(e))return TRUE;
    char type[64]{};
    GetClassName(h,type,sizeof(type));
    if(strcmp(type,"SysListView32"))return TRUE;
    *reinterpret_cast<HWND*>(out)=e;
    return FALSE;
}
BOOL locate(HWND h,LPARAM out) {
    EnumChildWindows(h,child,out);
    return !*reinterpret_cast<HWND*>(out);
}
void attach() {
    HWND e{};
    EnumWindows(locate,LPARAM(&e));
    if(!e)return;
    auto previewWindow=GetDlgItem(e,1046);
    parentProc=(WNDPROC)GetWindowLong(e,GWL_WNDPROC);
    waveProc=(WNDPROC)GetWindowLong(previewWindow,GWL_WNDPROC);
    if(!parentProc || !waveProc)return;
    explorer=e;wave=previewWindow;list=GetDlgItem(e,1001);
    SetWindowLong(e,GWL_WNDPROC,LONG_PTR(parent));
    SetWindowLong(wave,GWL_WNDPROC,LONG_PTR(preview));
    rows.reset(e,list,resources.c_str(),toggle);
    installViews(list,wave);
    addMenu();
    ensureColumns();
    sizes::attach(e,list);
}
void update(){
    if(paused || changing)return;
    const auto now=Clock::now();
#ifdef REQUIEM_ENABLE_EXPLORER_FRAME
    if(explorer && IsWindow(explorer) && requiem::explorer_frame::minimized(explorer))return;
#endif
    if(explorer && (!IsWindow(explorer) || (bar && GetMenu(explorer)!=bar) || !IsWindowVisible(explorer) ||
       GetDlgItem(explorer,1001)!=list || GetDlgItem(explorer,1046)!=wave))detach();
    if(now-scanned>300ms){
        scanned=now;
        if(!explorer)attach();
        else {ensureColumns();if(!bar)addMenu();}
    }
    if(!explorer)return;
    if(anyColumn() && now-lastRows>120ms)refreshRows();
    refreshSource();
    similarity::update(explorer);
    search_tags::update(explorer);
    sidebar::update(explorer);
    if(browser_tabs::enabled())browser_tabs::update(explorer);
    sound_search::update(explorer);
    right_sidebar::update(explorer,list,rows);
    auto play=audition::cursor(explorer);
    bool changed=play.has_value()!=cursor.has_value() ||
        (play && cursor && (play->fraction!=cursor->fraction || play->path!=cursor->path));
    cursor=std::move(play);
    if(covers::changed() || ((peaks.tick() || changed) && column>=0))repaint(true,false);
}
}
#ifdef __linux__
int preview_panel::backgroundColor(){
    int bg=theme?theme("col_main_bg",0):-1;
    return bg==-1?GetSysColor(COLOR_3DFACE):bg&0xffffff;
}
#endif
bool extendHeaderMenu(HMENU root){
    if(!explorer || !root)return false;
    bool header=false;
    for(int i=0;i<GetMenuItemCount(root);++i)
        if(GetMenuItemID(root,i)==42172)header=true;
    if(!header)return false;
    for(int i=0;i<GetMenuItemCount(root);++i)extendNativeMenu(GetSubMenu(root,i));
    for(auto c:listColumns)if(c->index>=0)DeleteMenu(root,10040000+c->index,MF_BYCOMMAND);
    return true;
}
Drawing drawing(bool previewOnly){
    Drawing d;
    if(!explorer)return d;
    if(previewOnly){
        if(auto view=segmentView(d.height)){
            d.blocks=view->silenceBlocks();
            const auto bg=previewBackground();
            d.silenceStyle=silenceStyle(GetRValue(bg),GetGValue(bg),GetBValue(bg));
        }
    } else if(!changing){
        if(fileGrid && count()>0)d.gridColor=color("genlist_grid",GetSysColor(COLOR_3DSHADOW));
        if(!anyColumn())return d;
        // Use the live viewport for cache hits even before the next timer tick.
        const int start=std::max(0,ListView_GetTopIndex(list));
        const int end=std::min(ListView_GetItemCount(list),start+std::clamp(ListView_GetCountPerPage(list)+2,1,512));
        d.playColor=color("explorer_grid",GetSysColor(COLOR_BTNTEXT));
        for(int i=start;i<end;++i){
            const auto path=rows.path(i);
            if(path.empty())continue;
            RECT r{};
            if(artwork.index>=0 && ListView_GetSubItemRect(list,i,artwork.index,LVIR_BOUNDS,&r))
                if(auto pic=covers::find(path))d.pictures.push_back({r,pic});
            if(column<0 || !ListView_GetSubItemRect(list,i,column,LVIR_BOUNDS,&r) || r.right-r.left<8 ||
               r.bottom<=r.top || r.right-r.left>8192)continue;
            r.left+=3;r.right-=3;
            int x=cursor && cursor->path==path?r.left+int((r.right-r.left-1)*cursor->fraction):-1;
            bool sel=ListView_GetItemState(list,i,LVIS_SELECTED)&LVIS_SELECTED;
            auto ink=color(sel?(GetFocus()==list?"genlist_selfg":"genlist_seliafg"):"genlist_fg",GetSysColor(COLOR_BTNTEXT));
            d.cells.push_back({i,r,peaks.find(path),ink,x});
        }
    }
    return d;
}
bool clickRow(int x,int y,bool twice){
    if(changing || !list || !ours(waveform))return false;
    refreshRows();
    for(auto& row:visible){
        RECT r{};
        if(ListView_GetSubItemRect(list,row.first,column,LVIR_BOUNDS,&r) && x>=r.left && x<r.right &&
           y>=r.top && y<r.bottom && r.right-r.left>7){
            if(!(twice?audition::doubleClickPreviews():audition::autoPlayEnabled()))return false;
            double fraction=std::clamp(double(x-r.left-3)/(r.right-r.left-7),0.,1.);
            auto path=row.second;
            return preview_panel::seekFromRow(explorer,row.first,path,fraction);
        }
    }
    return false;
}
bool initialize(reaper_plugin_info_t* info){
    auto fn=info->GetFunc;
    read=(decltype(read))fn("GetExtState");
    write=(decltype(write))fn("SetExtState");
    theme=(decltype(theme))fn("GetThemeColor");
    toggle=(decltype(toggle))fn("GetToggleCommandStateEx");
    auto path=(const char*(*)())fn("GetResourcePath");
    if(!read || !write || !toggle || !path || !audition::init(fn) || !peaks.init(fn))return false;
    resources=audition::decode(path());
    browser_tabs::init(info,path(),rows);
    saved_searches::init(info,path(),rows);
    similarity::init(info,path(),rows);
    sidebar::init(info,path());
    right_sidebar::init(info);
    search_tags::init(info,rows);
    preview_path::init(fn,rows);
    sizes::init(read,write);
    loadColumns(read);covers::init(fn);
    preview_panel::init(fn,peaks);
    preview_path::enabled=*setting(previewPathKey)!='0';
    thresholdIndex=savedThresholdIndex(setting(thresholdKey));
    audition::setSilenceThreshold(silenceThresholds[thresholdIndex]);
    skip=*setting("SkipSilence")!='0';
    segments=*setting("DragAudioSegments")=='1';
    fromHead=*setting("PlayFromSegmentStart")!='0';
    gapIndex=savedGapIndex(setting("MinSilenceMs"));
    audition::setSkipSilence(skip);
    audition::setMinimumSilence(gapIndex?minima[gapIndex-1].ms:0);
    return true;
}
void service(){
    try {update();}catch(...){paused=true;detach();}
}
void refreshExplorer(){scanned={}; service();}
void shutdown(){artwork_menu::shutdown();detach();browser_tabs::shutdown();sidebar::shutdown();search_tags::shutdown();rows.shutdown();peaks.shutdown();covers::shutdown();}
}
