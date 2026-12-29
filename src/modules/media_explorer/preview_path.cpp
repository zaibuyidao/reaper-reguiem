#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#endif
#include "preview_path.hpp"
#include "search_tags.hpp"
#include "rows.hpp"
#include "silence.hpp"
#include <algorithm>
#include <chrono>
#include <string_view>

namespace media::preview_path {
namespace {
constexpr int channelsId=1457;
constexpr int filenameId=1014;
requiem::RowResolver* rows{};
HWND panel{},hiddenFilename{};
std::wstring file,origin;
using Clock=std::chrono::steady_clock;
struct Navigation {
    std::wstring folder,location,search;
    std::optional<requiem::RowResolver::Database> opening;
    Clock::time_point deadline{};
} pending;
struct Folder {
    size_t start,end;
    int left{},right{};
};
std::vector<Folder> folders;
RECT last{};
bool dirty{};
int hovered=-1;

// Keep REAPER's label alive so it continues to receive filename updates.
// Restore only a control that was visible before we hid it.
void syncFilename(HWND explorer){
    auto label=explorer?GetDlgItem(explorer,filenameId):nullptr;
    if(hiddenFilename && hiddenFilename!=label){
        auto old=hiddenFilename;
        hiddenFilename=nullptr;
        if(IsWindow(old) && GetDlgItem(GetParent(old),filenameId)==old)
            ShowWindow(old,SW_SHOWNA);
    }
    if(label && IsWindowVisible(label)){
        hiddenFilename=label;
        ShowWindow(label,SW_HIDE);
    }
}

void hover(int index){
    if(hovered==index)return;
    hovered=index;
    InvalidateRect(panel,nullptr,FALSE);
}

int hoverColor(int ink){
#ifdef _WIN32
    auto accent=GetSysColor(COLOR_HOTLIGHT);
#else
    auto accent=RGB(0,96,172);
#endif
    // Lighten the link color on a dark transport.
    if(GetRValue(ink)+GetGValue(ink)+GetBValue(ink)>3*128)
        return RGB((GetRValue(accent)+255)/2,(GetGValue(accent)+255)/2,(GetBValue(accent)+255)/2);
    return accent;
}

void split(){
    folders.clear();
#ifdef _WIN32
    constexpr auto separators=L"\\/";
    // A UNC share is the first navigable directory, not the server alone.
    size_t first=0;
    if(file.size()>2 && file.find_first_not_of(separators)==2){
        first=file.find_first_of(separators,2);
        if(first==file.npos)return;
        ++first;
    }
#else
    constexpr auto separators=L"/";
    size_t first=0;
#endif
    size_t start=0;
    for(auto end=file.find_first_of(separators,first);end!=file.npos;end=file.find_first_of(separators,start)){
        if(end>start || !start)folders.push_back({start,end});
        start=end+1;
    }
}
// The address combo opens a database immediately but leaves the shortcut
// tree pointing at the previous library. A normal tree selection would
// queue a second navigation that clears the restored query and selection.
#ifdef _WIN32
LRESULT CALLBACK syncTree(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR tree,DWORD_PTR item){
    if(msg==WM_NOTIFY && l){
        auto& hdr=*reinterpret_cast<NMHDR*>(l);
        if(hdr.hwndFrom==HWND(tree) && (hdr.code==TVN_SELCHANGEDW || hdr.code==TVN_SELCHANGEDA) &&
           reinterpret_cast<NMTREEVIEWW*>(l)->itemNew.hItem==HTREEITEM(item))return 0;
    }
    return DefSubclassProc(h,msg,w,l);
}
#else
HWND syncingTree{};
#endif
void highlightDatabase(HWND owner,const std::wstring& location,const std::wstring& address){
    constexpr std::wstring_view suffix=L".ReaperFileList";
    if(address.size()<suffix.size() || address.compare(address.size()-suffix.size(),suffix.size(),suffix)!=0 ||
       location.empty() || rows->location()!=location)return;
    HWND tree=GetDlgItem(owner,1000);
    if(!tree)return;
    HTREEITEM match{};
#ifdef _WIN32
    const auto& target=location;
    std::wstring label(target.size()+2,L'\0');
#else
    auto target=silence::utf8(location);
    std::string label(target.size()+2,'\0');
#endif
    TVITEM item{};
    item.mask=TVIF_HANDLE|TVIF_TEXT;
    item.pszText=label.data();
    item.cchTextMax=int(label.size());
    for(auto node=TreeView_GetRoot(tree);node;node=TreeView_GetNextSibling(tree,node)){
        item.hItem=node;
        if(!TreeView_GetItem(tree,&item) || target!=label.c_str())continue;
        if(match)return; // Identical captions cannot identify a unique shortcut.
        match=node;
    }
    if(!match || TreeView_GetSelection(tree)==match)return;
#ifdef _WIN32
    if(!SetWindowSubclass(owner,syncTree,UINT_PTR(tree),DWORD_PTR(match)))return;
    TreeView_SelectItem(tree,match);
    RemoveWindowSubclass(owner,syncTree,UINT_PTR(tree));
#else
    syncingTree=tree;
    TreeView_SelectItem(tree,match);
    syncingTree=nullptr;
#endif
}
// Select an address just like the native history dropdown. Opening a directory
// as media would replace REAPER's preview source, even in keep-playing mode.
void browse(HWND explorer,const std::wstring& target){
    auto box=GetDlgItem(explorer,1002);
    if(!box || target.empty())return;
#ifdef _WIN32
    auto text=target.c_str();
#else
    auto utf8=silence::utf8(target);
    auto text=utf8.c_str();
#endif
    auto index=SendMessage(box,CB_FINDSTRINGEXACT,WPARAM(-1),LPARAM(text));
    if(index<0)index=SendMessage(box,CB_ADDSTRING,0,LPARAM(text));
    if(index<0)return;
    SendMessage(box,CB_SETCURSEL,index,0);
    SendMessage(explorer,WM_COMMAND,MAKEWPARAM(1002,CBN_SELCHANGE),LPARAM(box));
}
void browseFolder(HWND explorer,std::wstring folder){
    if(folder.size()>1 && folder[folder.size()-2]!=L':')folder.pop_back();
    if(rows->location()!=folder)browse(explorer,folder);
}
void follow(size_t index){
    if(index>=folders.size() || !rows)return;
    pending={};
    auto folder=file.substr(0,folders[index].end+1);
    if(!search_tags::enabled()){
        browseFolder(GetParent(panel),std::move(folder));
        return;
    }
    pending.folder=std::move(folder);
    pending.location=rows->location();
    pending.search=rows->search();
    rows->requestDatabase(file,origin);
}
void navigate(HWND explorer){
    if(pending.folder.empty())return;
    if(!search_tags::enabled()){pending={};return;}
    const auto location=rows->location();
    if(!pending.opening){
        // Discard a slow lookup if the user has already browsed elsewhere.
        if(location!=pending.location || rows->search()!=pending.search){pending={};return;}
        auto db=rows->takeDatabase();
        if(!db)return;
        if(db->name.empty()){
            auto folder=std::move(pending.folder);
            pending={};
            browseFolder(explorer,std::move(folder));
            return;
        }
        if(!db->matches(location)){
            pending.opening=*db;
            pending.deadline=Clock::now()+std::chrono::seconds(3);
            browse(explorer,db->name);
            return; // Directory changes clear the old query asynchronously.
        }
    }else if(!pending.opening->matches(location)){
        if(location!=pending.location || Clock::now()>pending.deadline)pending={};
        return;
    }
    auto folder=std::move(pending.folder);
    pending={};
    search_tags::filterFolder(explorer,folder);
}

// Shorten the visible text only. Even a partially visible folder retains
// its complete target, and neither the ellipsis nor the filename is a link.
template<class Measure>
size_t fit(int width,Measure measure){
    if(measure(file)<=width)return 0;
    width-=measure(L"\u2026");
    size_t lo=0,hi=file.size();
    while(lo<hi){
        auto mid=(lo+hi+1)/2;
        if(measure(file.substr(file.size()-mid))<=width)lo=mid;
        else hi=mid-1;
    }
#ifdef _WIN32
    if(lo && IS_LOW_SURROGATE(file[file.size()-lo]))--lo;
#endif
    return file.size()-lo;
}
#ifdef _WIN32
int linkAt(HWND h,POINT p){
    LHITTESTINFO hit{};
    hit.pt=p;
    hit.item.mask=LIF_ITEMINDEX;
    return SendMessageW(h,LM_HITTEST,0,LPARAM(&hit))?hit.item.iLink:-1;
}
LRESULT CALLBACK track(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(msg==WM_MOUSEMOVE){
        if(hovered<0){
            TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,h,0};
            TrackMouseEvent(&event);
        }
        hover(linkAt(h,{short(LOWORD(l)),short(HIWORD(l))}));
    }
    if(msg==WM_MOUSELEAVE)hover(-1);
    if(msg==WM_NCDESTROY){
        RemoveWindowSubclass(h,track,id);
        if(panel==h)panel=nullptr;
    }
    return DefSubclassProc(h,msg,w,l);
}
HWND create(HWND parent){
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LINK_CLASS};
    InitCommonControlsEx(&controls);
    auto h=CreateWindowExW(0,WC_LINK,L"",WS_CHILD|LWS_RIGHT|LWS_NOPREFIX|LWS_USECUSTOMTEXT,
                           0,0,0,0,parent,nullptr,nullptr,nullptr);
    if(h && !SetWindowSubclass(h,track,1,0)){DestroyWindow(h);return nullptr;}
    return h;
}
HFONT font{};
COLORREF ink{};
size_t firstLink{};
void render(int left,int width,int top,int height){
    auto dc=GetDC(panel);
    auto prev=SelectObject(dc,font);
    auto measure=[dc](const std::wstring& s){
        SIZE size{};
        GetTextExtentPoint32W(dc,s.data(),int(s.size()),&size);
        return size.cx;
    };
    auto offset=fit(width-2,measure);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc,&tm);
    SelectObject(dc,prev);
    // Use the same foreground for folders, separators and the filename.
    SendMessageW(GetParent(panel),WM_CTLCOLORSTATIC,WPARAM(dc),LPARAM(panel));
    ink=GetTextColor(dc);
    ReleaseDC(panel,dc);
    top+=std::max(0,(height-int(tm.tmHeight))/2);
    height=std::min(height,int(tm.tmHeight)+1);
    // SysLink wraps the markup against its current client width.
    SetWindowPos(panel,nullptr,left,top,width,height,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
    SendMessageW(panel,WM_SETFONT,WPARAM(font),FALSE);

    std::wstring markup=offset?L"\u2026":L"";
    size_t cursor=offset;
    firstLink=0;
    for(auto& dir:folders){
        if(dir.end<=offset){++firstLink;continue;}
        auto start=std::max(offset,dir.start);
        markup.append(file,cursor,start-cursor);
        markup+=L"<a>";
        markup.append(file,start,dir.end-start);
        cursor=dir.end;
        markup+=L"</a>";
    }
    markup.append(file,cursor);
    SetWindowTextW(panel,markup.c_str());
}
#else
int pressed=-1;
#ifdef __linux__
int (*theme)(const char*,int){};
int color(const char* key,int fallback){
    auto value=theme?theme(key,0):-1;
    return value==-1?GetSysColor(fallback):value&0xffffff;
}
#endif
int hit(int x,int y){
    RECT r{};
    GetClientRect(panel,&r);
    if(y>=0 && y<r.bottom)for(size_t i=0;i<folders.size();++i)
        if(x>=folders[i].left && x<folders[i].right)return int(i);
    return -1;
}
void paint(HWND h,HDC dc){
    RECT r{};
    GetClientRect(h,&r);
#ifdef __APPLE__
    SWELL_FillDialogBackground(dc,&r,0);
    auto ink=GetSysColor(COLOR_BTNTEXT);
#else
    auto background=CreateSolidBrush(color("col_main_bg",COLOR_3DFACE));
    FillRect(dc,&r,background);
    DeleteObject(background);
    auto ink=color("col_main_text",COLOR_BTNTEXT);
#endif
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,ink);
    constexpr int flags=DT_SINGLELINE|DT_NOPREFIX;
    auto measure=[dc](const std::wstring& s){
        RECT box{};
        DrawText(dc,silence::utf8(s).c_str(),-1,&box,flags|DT_CALCRECT);
        return int(box.right);
    };
    auto offset=fit(r.right,measure);
    std::wstring prefix=offset?L"\u2026":L"";
    r.left=std::max(0,int(r.right)-measure(prefix+file.substr(offset)));
    auto draw=[&](int left,const std::wstring& part,int textColor){
        if(part.empty())return;
        auto box=r;
        box.left=left;
        SetTextColor(dc,textColor);
        DrawText(dc,silence::utf8(part).c_str(),-1,&box,flags|DT_VCENTER);
    };
    size_t cursor=offset;
    int x=r.left;
    for(size_t i=0;i<folders.size();++i){
        auto& dir=folders[i];
        dir.left=dir.right=0;
        auto end=dir.end?dir.end:size_t(1);
        if(end<=offset)continue;
        auto start=std::max(offset,dir.start);
        draw(x,prefix+file.substr(cursor,start-cursor),ink);
        dir.left=r.right-measure(file.substr(start));
        dir.right=r.right-measure(file.substr(end));
        draw(dir.left,file.substr(start,end-start),int(i)==hovered?hoverColor(ink):ink);
        cursor=end;
        prefix.clear();
        x=dir.right;
    }
    draw(x,prefix+file.substr(cursor),ink);
}
LRESULT proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        if(dc)paint(h,dc);
        EndPaint(h,&ps);
        return 0;
    }
    if(msg==WM_MOUSEMOVE)hover(hit(GET_X_LPARAM(l),GET_Y_LPARAM(l)));
    if(msg==WM_SETCURSOR){
        POINT p{};
        GetCursorPos(&p);
        ScreenToClient(h,&p);
        SetCursor(LoadCursor(nullptr,hit(p.x,p.y)>=0?IDC_HAND:IDC_ARROW));
        return TRUE;
    }
    if(msg==WM_LBUTTONDOWN){
        pressed=hit(GET_X_LPARAM(l),GET_Y_LPARAM(l));
        if(pressed>=0)SetCapture(h);
        return 0;
    }
    if(msg==WM_LBUTTONUP){
        auto index=pressed;
        pressed=-1;
        if(GetCapture()==h)ReleaseCapture();
        if(index>=0 && index==hit(GET_X_LPARAM(l),GET_Y_LPARAM(l)))follow(index);
        return 0;
    }
    if(msg==WM_CAPTURECHANGED || msg==WM_DESTROY)pressed=-1;
    if(msg==WM_DESTROY && panel==h)panel=nullptr;
    return DefWindowProc(h,msg,w,l);
}
HWND create(HWND parent){
    return SWELL_CreateDialog(nullptr,nullptr,parent,(DLGPROC)proc,0);
}
#endif
}

#ifdef _WIN32
bool notify(NMHDR* header){
    if(!panel || header->hwndFrom!=panel)return false;
    if(header->code==NM_CUSTOMTEXT){
        auto& text=*reinterpret_cast<NMCUSTOMTEXT*>(header);
        if(text.uFormat&DT_CALCRECT)return false;
        auto& r=*text.lpRect;
        auto old=SelectObject(text.hDC,font);
        bool active=text.fLink && hovered>=0 &&
            linkAt(panel,{(r.left+r.right)/2,(r.top+r.bottom)/2})==hovered;
        auto previous=SetTextColor(text.hDC,active?hoverColor(ink):ink);
        DrawTextW(text.hDC,text.lpString,text.nCount,&r,text.uFormat|DT_NOPREFIX);
        SetTextColor(text.hDC,previous);
        SelectObject(text.hDC,old);
        return true;
    }
    if(header->code!=NM_CLICK && header->code!=NM_RETURN)return false;
    int index=reinterpret_cast<NMLINK*>(header)->item.iLink;
    if(index>=0)follow(firstLink+index);
    return true;
}
#endif
void cancelNavigation(){pending={};}
void navigate(HWND explorer,const std::wstring& target){browse(explorer,target);}
#ifndef _WIN32
bool syncingShortcut(const NMHDR& header){
    return syncingTree && header.hwndFrom==syncingTree && header.code==TVN_SELCHANGED;
}
#endif
void restoreLocation(HWND explorer,const std::wstring& location,const std::wstring& address){
    if(!rows || address.empty())return;
    if(rows->location()!=location || rows->address()!=address)browse(explorer,address);
    highlightDatabase(explorer,location,address);
}
void openContainingFolder(HWND explorer,const std::wstring& path){
    if(!rows)return;
#ifdef _WIN32
    auto end=path.find_last_of(L"\\/");
#else
    auto end=path.rfind(L'/');
#endif
    if(end==path.npos)return;
    pending={};
    auto folder=path.substr(0,end+1);
    // A gallery cover belongs to this view. Never switch a folder browser
    // to a database just because the same file also occurs in its index.
    if(rows->databaseFolders())search_tags::filterFolder(explorer,folder);
    else browseFolder(explorer,std::move(folder));
}
void init([[maybe_unused]] void* (*fn)(const char*),requiem::RowResolver& resolver){
    rows=&resolver;
#ifdef __linux__
    theme=reinterpret_cast<decltype(theme)>(fn("GetThemeColor"));
#endif
}
static void clearLinks(){
    auto old=panel;
    panel=nullptr;
    pending={};
    if(old && IsWindow(old))DestroyWindow(old);
    file.clear();
    origin.clear();
    folders.clear();
    hovered=-1;
    last={};
}
void detach(){
    clearLinks();
    syncFilename(nullptr);
}
void relayout(){
    if(!panel)return;
    auto parent=GetParent(panel);
    auto button=GetDlgItem(parent,channelsId);
    RECT b{},area{};
    if(!button || !IsWindowVisible(button) || !GetWindowRect(button,&b)){
        if(IsWindowVisible(panel))ShowWindow(panel,SW_HIDE);
        return;
    }
    GetClientRect(parent,&area);
    POINT a{b.right,b.top},z{b.right,b.bottom};
    ScreenToClient(parent,&a);
    ScreenToClient(parent,&z);
    RECT rect{a.x+6,std::min(a.y,z.y),area.right-5,std::max(a.y,z.y)};
    int width=rect.right-rect.left,top=rect.top,height=rect.bottom-rect.top;
    if(width<height || height<=0){
        if(IsWindowVisible(panel))ShowWindow(panel,SW_HIDE);
        return;
    }
#ifdef _WIN32
    auto current=HFONT(SendMessageW(button,WM_GETFONT,0,0));
    if(!current)current=HFONT(GetStockObject(DEFAULT_GUI_FONT));
    if(font!=current){font=current;dirty=true;}
#endif
    if(!dirty && last.left==rect.left && last.right==rect.right && last.top==rect.top &&
       last.bottom==rect.bottom && IsWindowVisible(panel))return;
    dirty=false;
    hovered=-1;
    last=rect;
#ifdef _WIN32
    render(rect.left,width,top,height);
#else
    SetWindowPos(panel,nullptr,rect.left,top,width,height,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
#endif
    if(!IsWindowVisible(panel))ShowWindow(panel,SW_SHOWNA);
    InvalidateRect(panel,nullptr,TRUE);
}
void update(HWND explorer,const std::wstring& path){
    syncFilename(explorer);
    if(!rows || path.empty()){
        if(panel)clearLinks();
        return;
    }
    if(!panel){
        panel=create(explorer);
        if(!panel)return;
        dirty=true;
    }
    if(file!=path){
        pending={};
        origin=rows->location();
        file=path;
        split();
        dirty=true;
    }
    navigate(explorer);
    relayout();
#ifndef _WIN32
    // SWELL does not send WM_MOUSELEAVE. Check for exit on the host UI tick.
    if(hovered>=0){
        POINT p{};
        GetCursorPos(&p);
        if(WindowFromPoint(p)!=panel)hover(-1);
        else{
            ScreenToClient(panel,&p);
            hover(hit(p.x,p.y));
        }
    }
#endif
}
}
