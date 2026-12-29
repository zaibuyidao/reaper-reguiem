#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#endif
#include "browser_tabs.hpp"
#include "list_order.hpp"
#include "tab_strip.hpp"
#include "preview_io.hpp"
#include "preview_path.hpp"
#include "right_sidebar.hpp"
#include "rows.hpp"
#include "search_tags.hpp"
#include "sidebar.hpp"
#include "silence.hpp"
#include "similarity.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <future>

namespace media::browser_tabs {
namespace {
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;
Session pages;
constexpr char enabledKey[]="EnableTabs";
bool useTabs{};
void (*setSetting)(const char*,const char*,const char*,bool){};
HWND owner{},list{};
requiem::RowResolver* rows{};
std::filesystem::path file;
bool (*input)(const char*,int,const char*,char*,int){};
int (*theme)(const char*,int){};
strip::Tooltip tooltip{};
std::future<bool> writing;
Clock::time_point checkpoint{},nextRead{};
bool switching{};
// REAPER treats programmatic list selections as preview requests. Only
// silence notifications emitted by our writes, never user input between ticks.
struct RestoreScope {
    bool previous=switching;
    RestoreScope(){switching=true;}
    ~RestoreScope(){switching=previous;}
};
struct Startup {
    Clock::time_point after{},deadline{};
    std::wstring location;
    bool active() const {return deadline!=Clock::time_point{};}
    bool ready(){
        auto now=Clock::now();
        if(now>=deadline)return true;
        auto current=rows->location();
        if(current!=location){
            location=std::move(current);
            after=now+120ms;
        }
        return !location.empty() && now>=after;
    }
} startup;
// The search field changes immediately, but REAPER can keep the
// previous results for another 250 ms, even with the same first filename.
constexpr auto selectionDelay=350ms;
struct Pending {
    Clock::time_point after{},deadline{};
    std::wstring location;
    bool active{},retry{};
} pending;
void changed(){
    strip::redraw();
    checkpoint=Clock::now()+500ms;
}
bool persist(bool closing){
    try{
        if(writing.valid()){
            if(!closing && writing.wait_for(0ms)!=std::future_status::ready)return false;
            writing.get();
        }
        checkpoint={};
        // Disk I/O and potentially large result snapshots stay off the UI
        // thread while browsing. Finish the last write before plugin unload.
        if(closing)return save(file,pages);
        writing=std::async(std::launch::async,save,file,pages);
        return true;
    }catch(...){
        // Keep the session usable in memory if a background write fails.
        checkpoint={};
        return false;
    }
}
void capture(bool full){
    if(switching || startup.active() || !list || !IsWindow(list) || !GetDlgItem(owner,1002))return;
    auto& tab=pages.active();
    auto location=rows->location();
    // Do not save an intermediate empty list during a rapid switch. The
    // sidebar, however, may have already received a new edit or selection.
    bool loading=pending.active && pending.location==location;
    auto oldLocation=tab.location;
    auto oldSide=std::move(tab.side);
    auto oldSearch=tab.search;
    auto oldDraft=tab.similar.draft;
    auto oldResult=tab.similar.result;
    tab.location=location;
    tab.side=sidebar::capture();
    if(!loading || !pending.retry || !rows->search().empty())tab.search=search_tags::capture();
    tab.metadata=right_sidebar::metadataPage();
    similarity::capture(tab.similar,tab.location,tab.address);
    if(!tab.similar.result && (full || oldLocation!=location || oldResult))
        tab.address=rows->address();
    // A new selection made during the delayed refresh takes precedence.
    if(full && (!loading || ListView_GetSelectedCount(list)>0)){
        tab.sort=sortOrder(list);
        tab.top=std::max(0,int(ListView_GetTopIndex(list)));
        tab.selected.clear();
        int count=ListView_GetItemCount(list);
        tab.selectAll=count>1 && int(ListView_GetSelectedCount(list))==count?count:0;
        for(int i=-1;!tab.selectAll;){
            int next=ListView_GetNextItem(list,i,LVNI_SELECTED);
            if(next<=i || next<0)break;
            i=next;
            tab.selected.push_back({i,rows->rowName(i)});
        }
    }
    if(oldLocation!=tab.location || oldSide.page!=tab.side.page || oldSide.query!=tab.side.query ||
       oldSide.category!=tab.side.category || oldSide.catId!=tab.side.catId ||
       oldSearch.text!=tab.search.text || oldSearch.locked!=tab.search.locked ||
       oldSearch.filter.path!=tab.search.filter.path || oldSearch.filter.ucs.label!=tab.search.filter.ucs.label ||
       oldSearch.filter.metadata.label!=tab.search.filter.metadata.label ||
       oldDraft!=tab.similar.draft || oldResult!=tab.similar.result)changed();
}
void restoreSelection(){
    if(!pending.active || Clock::now()<pending.after)return;
    RestoreScope restoring;
    auto& tab=pages.active();
    if(rows->location()!=pending.location){pending={};return;}
    // Some native directory changes clear the search one tick later.
    if(rows->search()!=tab.search.text){
        if(pending.retry && rows->search().empty()){
            pending.retry=false;
            search_tags::restore(owner,tab.search);
            pending.after=Clock::now()+selectionDelay;
            return;
        }
        pending={};
        return;
    }
    if(ListView_GetSelectedCount(list)>0){pending={};return;}
    int count=ListView_GetItemCount(list);
    int needed=tab.selected.empty()?tab.top:std::max(tab.top,tab.selected.back().index);
    auto now=Clock::now();
    if(now<pending.deadline){
        if((!tab.selected.empty() || tab.top) && count<=needed)return;
        // A slow search can still show a full list of unrelated files.
        if((tab.selectAll && tab.selectAll!=count) || (!tab.selected.empty() &&
           rows->rowName(tab.selected.front().index)!=tab.selected.front().name)){
            pending.after=now+50ms;
            return;
        }
    }
    pending={};
    if(!count)return;
    if(tab.selectAll==count)ListView_SetItemState(list,-1,LVIS_SELECTED,LVIS_SELECTED);
    // Avoid selecting an unrelated file after a database has changed.
    bool focus=true;
    for(auto& item:tab.selected){
        if(item.index>=count || rows->rowName(item.index)!=item.name)continue;
        int flags=LVIS_SELECTED|(focus?LVIS_FOCUSED:0);
        ListView_SetItemState(list,item.index,flags,flags);
        focus=false;
    }
    int top=std::min(count-1,tab.top);
    if(top!=ListView_GetTopIndex(list)){
        ListView_EnsureVisible(list,std::min(count-1,top+std::max(0,int(ListView_GetCountPerPage(list))-1)),FALSE);
        ListView_EnsureVisible(list,top,FALSE);
    }
}
#ifdef _WIN32
// The address combo opens a database immediately but leaves the shortcut
// tree pointing at the previous library. A normal tree selection would
// queue a second navigation that clears the restored query and selection.
LRESULT CALLBACK syncTree(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR tree,DWORD_PTR item){
    if(msg==WM_NOTIFY && l){
        auto& hdr=*reinterpret_cast<NMHDR*>(l);
        if(hdr.hwndFrom==HWND(tree) && (hdr.code==TVN_SELCHANGEDW || hdr.code==TVN_SELCHANGEDA) &&
           reinterpret_cast<NMTREEVIEWW*>(l)->itemNew.hItem==HTREEITEM(item))return 0;
    }
    return DefSubclassProc(h,msg,w,l);
}
void highlightDatabase(const Tab& tab){
    if(std::filesystem::path(tab.address).extension()!=L".ReaperFileList" ||
       tab.location.empty() || rows->location()!=tab.location)return;
    HWND tree=GetDlgItem(owner,1000);
    if(!tree)return;
    HTREEITEM match{};
    std::wstring label(tab.location.size()+2,L'\0');
    TVITEMW item{};
    item.mask=TVIF_TEXT;
    item.pszText=label.data();
    item.cchTextMax=int(label.size());
    for(auto node=TreeView_GetRoot(tree);node;node=TreeView_GetNextSibling(tree,node)){
        item.hItem=node;
        if(!TreeView_GetItem(tree,&item) || tab.location!=label.c_str())continue;
        if(match)return; // Identical captions cannot identify a unique shortcut.
        match=node;
    }
    if(!match || TreeView_GetSelection(tree)==match)return;
    if(!SetWindowSubclass(owner,syncTree,UINT_PTR(tree),DWORD_PTR(match)))return;
    TreeView_SelectItem(tree,match);
    RemoveWindowSubclass(owner,syncTree,UINT_PTR(tree));
}
#endif
void activate(bool initial=false){
    startup={};
    RestoreScope restoring;
    pending={};
    auto& tab=pages.active();
    preview_path::cancelNavigation();
    similarity::suspend();
    auto before=rows->location();
    bool result=similarity::restore(tab.similar,tab.location,tab.address);
    if(!result && (before!=tab.location || rows->address()!=tab.address))
        preview_path::navigate(owner,tab.address);
    similarity::finishSwitch();
#ifdef _WIN32
    if(!result)highlightDatabase(tab);
    if(tab.sort && tab.sort!=sortOrder(list)){
        unsigned command=10070000+std::abs(tab.sort)-1;
        SendMessage(owner,WM_COMMAND,command,0);
        if(sortOrder(list)==-tab.sort)SendMessage(owner,WM_COMMAND,command,0);
    }
#endif
    search_tags::restore(owner,tab.search);
    sidebar::restore(tab.side);
    right_sidebar::restorePage(tab.metadata);
    right_sidebar::invalidateRows();
    ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    auto now=Clock::now();
    pending={now+selectionDelay,now+3s,rows->location(),true,before!=rows->location()};
    if(!initial)SetFocus(list);
    changed();
}
bool valid(int index){return owner && !switching && index>=0 && index<int(pages.tabs.size());}
void insert(int source,bool duplicate){
    if(!valid(source))return;
    capture(true);
    auto& original=pages.tabs[source];
    Tab next;
    if(duplicate)next=original;
    else{
        next.address=original.address;
        next.location=original.location;
        next.similar.limit=original.similar.limit;
        next.metadata=original.metadata;
        next.sort=original.similar.result?original.similar.result->sort:original.sort;
    }
    pages.current=duplicate?source+1:int(pages.tabs.size());
    pages.tabs.insert(pages.tabs.begin()+pages.current,std::move(next));
    activate();
}
enum Action { New=1,Duplicate,Close,Others,Following,Same,First,Last,Left,Right,Rename };
}
void moveTab(int from,int to){
    if(!valid(from) || !valid(to) || from==to)return;
    auto& tabs=pages.tabs;
    if(from<to)std::rotate(tabs.begin()+from,tabs.begin()+from+1,tabs.begin()+to+1);
    else std::rotate(tabs.begin()+to,tabs.begin()+from,tabs.begin()+from+1);
    auto& current=pages.current;
    if(current==from)current=to;
    else if(current>from && current<=to)--current;
    else if(current<from && current>=to)++current;
    changed();
}
const Session& session(){return pages;}
void add(){insert(pages.current,false);}
void select(int index){
    if(!valid(index) || index==pages.current)return;
    capture(true);
    pages.current=index;
    activate();
}
void close(int index){
    if(!valid(index) || pages.tabs.size()==1)return;
    bool active=index==pages.current;
    pages.tabs.erase(pages.tabs.begin()+index);
    if(index<pages.current || pages.current==int(pages.tabs.size()))--pages.current;
    if(active)activate();
    else changed();
}
void menu(int index,POINT at){
    if(!valid(index))return;
    capture(true);
    auto popup=CreatePopupMenu();
    if(!popup)return;
    auto item=[&](int id,const char* label,bool enabled=true){
        int flags=!id?MF_SEPARATOR:enabled?MF_STRING:MF_GRAYED;
#ifdef _WIN32
        AppendMenuW(popup,flags,id,audition::decode(label).c_str());
#else
        InsertMenu(popup,GetMenuItemCount(popup),MF_BYPOSITION|flags,id,label);
#endif
    };
    auto& tabs=pages.tabs;
    int last=int(tabs.size())-1;
    const auto address=tabs[index].address;
    item(New,"New Tab");
    item(Duplicate,"Duplicate Tab");
    item(0,"");
    item(Close,"Close Tab",last>0);
    item(Others,"Close Other Tabs",last>0);
    item(Following,"Close Tabs to the Right",index<last);
    item(Same,"Close Other Tabs Using This Database",address.find(L".ReaperFileList")!=address.npos &&
         std::count_if(tabs.begin(),tabs.end(),[&](auto& tab){return tab.address==address;})>1);
    item(0,"");
    item(First,"Move Tab to Start",index>0);
    item(Last,"Move Tab to End",index<last);
    item(Left,"Move Tab Left",index>0);
    item(Right,"Move Tab Right",index<last);
    item(0,"");
    item(Rename,"Rename Tab...",input!=nullptr);
    auto host=owner;
    int action=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,at.x,at.y,0,owner,nullptr);
    DestroyMenu(popup);
    if(!valid(index) || owner!=host)return;
    switch(action){
        case New:insert(index,false);break;
        case Duplicate:insert(index,true);break;
        case Close:close(index);break;
        case Others:case Following:case Same:
            select(index);
            for(int i=last;i>=0;--i)
                if(i!=index && (action==Others || (action==Following?i>index:tabs[i].address==address)))close(i);
            break;
        case First:moveTab(index,0);break;
        case Last:moveTab(index,last);break;
        case Left:moveTab(index,index-1);break;
        case Right:moveTab(index,index+1);break;
        case Rename:{
            char name[1024]{};
            std::snprintf(name,sizeof(name),"%s",silence::utf8(tabs[index].name).c_str());
            if(input && input("Rename Tab",1,"Name (blank for automatic):,extrawidth=100",name,sizeof(name))
               && valid(index) && host==owner){
                tabs[index].name=audition::decode(name);
                changed();
            }
            break;
        }
    }
}
void init(reaper_plugin_info_t* host,const char* path,requiem::RowResolver& resolver){
    auto get=reinterpret_cast<const char*(*)(const char*,const char*)>(host->GetFunc("GetExtState"));
    setSetting=reinterpret_cast<decltype(setSetting)>(host->GetFunc("SetExtState"));
    auto stored=get?get("Requiem",enabledKey):nullptr;
    useTabs=stored && stored[0]=='1' && !stored[1];
    rows=&resolver;
    file=std::filesystem::u8path(path)/"Requiem"/"Data"/"MediaExplorerTabs.json";
    input=reinterpret_cast<decltype(input)>(host->GetFunc("GetUserInputs"));
    theme=reinterpret_cast<decltype(theme)>(host->GetFunc("GetThemeColor"));
    tooltip=reinterpret_cast<strip::Tooltip>(host->GetFunc("TrackCtl_SetToolTip"));
}
bool enabled(){return useTabs;}
bool restoringSelection(){return switching;}
void update(HWND explorer){
    if(!useTabs || switching || !explorer)return;
    if(owner!=explorer){
        detach();
        if(!strip::create(explorer,theme,tooltip))return;
        owner=explorer;
        list=GetDlgItem(owner,1001);
        if(pages.tabs.empty())pages=load(file);
        search_tags::setListInset(layout);
        right_sidebar::setListLayout(listTop,resize);
        similarity::setAddressResolver([]{return rows->address();});
        search_tags::relayout(owner);
        right_sidebar::relayout();
        if(pages.tabs.empty()){
            pages.tabs.emplace_back();
            capture(true);
        }else{
            // On a cold open REAPER can still post its last directory well
            // after the controls appear. Wait for a stable address, with a
            // bounded fallback for a legitimately empty address bar.
            auto now=Clock::now();
            startup={now+200ms,now+1500ms,rows->location()};
        }
        strip::redraw();
    }
    strip::update();
    if(startup.active()){
        if(!startup.ready())return;
        activate(true);
    }
    restoreSelection();
    auto now=Clock::now();
    if(now<nextRead)return;
    nextRead=now+200ms;
    bool due=checkpoint!=Clock::time_point{} && now>=checkpoint;
    capture(due);
    if(due)persist(false);
}
namespace {
void stop(bool release){
    if(!owner)return;
    capture(true);
    bool saved=persist(true);
    sidebar::cancelRestore();
    similarity::releaseTabs();
    right_sidebar::setListLayout(nullptr,nullptr);
    search_tags::setListInset(nullptr);
    strip::destroy();
    owner=list=nullptr;
    checkpoint=nextRead={};
    startup={};
    pending={};
    if(release && saved)pages={};
}
}
void detach(){stop(false);}
void toggle(HWND explorer){
    if(switching)return;
    if(useTabs){
        // Keep the live list, current filters and any running search intact.
        // Release the inset only after removing both layout callbacks.
        stop(true);
        useTabs=false;
        search_tags::relayout(explorer);
        right_sidebar::relayout();
    }else{
        useTabs=true;
        update(explorer);
    }
    if(setSetting)setSetting("Requiem",enabledKey,useTabs?"1":"0",true);
}
void shutdown(){
    detach();
    if(writing.valid())writing.wait();
    pages={};
    rows=nullptr;
    useTabs=false;
}
}
