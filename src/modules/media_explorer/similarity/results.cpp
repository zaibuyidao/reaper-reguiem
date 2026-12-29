#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "columns.hpp"
#include "list_order.hpp"
#include "artwork_catalog.hpp"
#include "preview_path.hpp"
#include "preview_io.hpp"
#include "rows.hpp"
#include "search_tags.hpp"
#include "silence.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace media::similarity {
namespace {
using Clock=std::chrono::steady_clock;
requiem::RowResolver* rows{};
std::wstring (*resolveAddress)(){};
fs::path resource,config,retired;
ExtraColumn scoreColumn{"Similarity",nullptr,"SimilarityWidthDIP","SimilarityOrder",0,85,0,true};
bool changingView{};
struct View {
    std::wstring original,label,location,caption;
    fs::path database,file;
    int sort{};
    std::vector<std::pair<std::string,std::string>> scores;
    std::weak_ptr<const Result> snapshot;
} view;
constexpr int track=22;
constexpr unsigned sortCommand=10070000;

// REAPER sorts the temporary list by its rank in Track #. Intercept display
// text only, so the user still sees the original track number and score.
int order(){
    return sortOrder(GetDlgItem(pane.owner,1001));
}
bool readingRank{};
int rankAt(int row){
    auto list=GetDlgItem(pane.owner,1001);
    readingRank=true;
#ifdef _WIN32
    wchar_t data[32]{};
    ListView_GetItemText(list,row,track,data,32);
    int n=_wtoi(data);
#else
    char data[32]{};
    ListView_GetItemText(list,row,track,data,32);
    int n=atoi(data);
#endif
    readingRank=false;
    return n;
}
void setOrder(int desired){
    if(!desired || desired==order())return;
    auto cmd=sortCommand+abs(desired)-1;
    SendMessage(pane.owner,WM_COMMAND,cmd,0);
    bool reverse=order()==-desired;
#ifndef _WIN32
    // SWELL does not expose native header sort arrows.
    int count=ListView_GetItemCount(GetDlgItem(pane.owner,1001));
    if(desired==track+1 && count>1)reverse=rankAt(0)>rankAt(count-1);
#endif
    if(reverse)SendMessage(pane.owner,WM_COMMAND,cmd,0);
}
void removeView(const fs::path& file){
    if(file.empty())return;
    auto box=pane.owner?GetDlgItem(pane.owner,1002):nullptr;
    if(box){
#ifdef _WIN32
        auto name=file.filename().wstring();
#else
        auto name=file.filename().string();
#endif
        auto index=SendMessage(box,CB_FINDSTRINGEXACT,WPARAM(-1),LPARAM(name.c_str()));
        if(index>=0 && index!=SendMessage(box,CB_GETCURSEL,0,0))
            SendMessage(box,CB_DELETESTRING,index,0);
    }
    std::error_code ec;
    fs::remove(file,ec);
}
template<class Item>
bool fillCell(const Item& item){
    if(!(item.mask&LVIF_TEXT) || !item.pszText || item.cchTextMax<=0 || item.iItem<0)return false;
    if(item.iSubItem!=track && item.iSubItem!=scoreColumn.index)return false;
    int n=rankAt(item.iItem);
    if(n<1 || n>int(view.scores.size()))return false;
    const auto& score=view.scores[n-1];
    const auto& value=item.iSubItem==track?score.second:score.first;
#ifdef _WIN32
    if constexpr(std::is_same_v<decltype(item.pszText),wchar_t*>)
        lstrcpynW(item.pszText,audition::decode(value.c_str()).c_str(),item.cchTextMax);
    else lstrcpynA(item.pszText,value.c_str(),item.cchTextMax);
#else
    snprintf(item.pszText,item.cchTextMax,"%s",value.c_str());
#endif
    return true;
}
void leave(bool restoreLocation,bool switchingTabs=false){
    if(view.location.empty() || changingView)return;
    changingView=true;
    auto old=std::move(view);
    view={};
    scoreColumn.hidden=true;
    const bool connected=pane.owner && IsWindow(pane.owner);
    if(connected){
        if(restoreLocation)preview_path::navigate(pane.owner,old.original);
        setOrder(old.sort);
    }
    search_tags::setResultTag({},connected && restoreLocation);
    // A tab switch navigates directly to the next target. Only remove
    // the history entry once the native address combo has left it.
    if(switchingTabs && connected && rows->location()==old.location)retired=std::move(old.file);
    else removeView(old.file);
    changingView=false;
    pane.redraw();
}
}

void setAddressResolver(std::wstring (*resolve)()){resolveAddress=resolve;}

namespace results {
void init(requiem::RowResolver& resolver,const fs::path& resources,const fs::path& ini){
    rows=&resolver;
    resource=resources;
    config=ini;
    registerViewColumn(scoreColumn);
}
void shutdown(){
    finishSwitch();
    unregisterViewColumn(scoreColumn);
    rows=nullptr;
}
bool active(){return !view.location.empty();}
bool switching(){return changingView;}
void close(){leave(true);}
void suspend(){leave(false,true);}
void finishSwitch(){
    removeView(retired);
    retired.clear();
}
void releaseTabs(){
    resolveAddress=nullptr;
    finishSwitch();
    view.snapshot.reset();
}
std::shared_ptr<const Result> capture(std::wstring& location,std::wstring& address){
    if(!active() || rows->location()!=view.location)return {};
    address=view.original;
    location=view.label;
    // Only tabs own snapshots. First capture may occur after a search
    // completed with tabs disabled, or after its worker was reused.
    if(auto cached=view.snapshot.lock())return cached;
    std::ifstream list(view.file,std::ios::binary);
    if(!list)return {};
    auto result=std::make_shared<Result>();
    result->files.assign(std::istreambuf_iterator<char>(list),{});
    result->caption=view.caption;
    result->sort=view.sort;
    result->scores=view.scores;
    view.snapshot=result;
    return result;
}
void update(){
    if(active() && rows->location()!=view.location){
        pane.message.clear();
        leave(false);
    }
}
fs::path currentDatabase(){
    if(!view.location.empty())return view.database;
    if(rows->browsingDatabase()){
        if(auto catalog=rows->artworkCatalog())return catalog->sourceFile;
        auto name=resolveAddress?fs::u8path(silence::utf8(resolveAddress())):
                                 fs::u8path(silence::utf8(rows->location())).filename();
        if(name.extension()==".ReaperFileList")return resource/"MediaDB"/name;
    }
    return {};
}
fs::path resultFile(){
    auto target=resource/"MediaDB"/("Requiem Similarity "+std::to_string(Clock::now().time_since_epoch().count())+".ReaperFileList");
    std::error_code ec;
    fs::create_directories(target.parent_path(),ec);
    return target;
}
bool show(View next,const fs::path& target,bool restoring){
    // Keep the current scores and tag until REAPER has opened the replacement.
    changingView=true;
    auto name=audition::decode(target.filename().u8string().c_str());
    preview_path::navigate(pane.owner,name);
    next.location=rows->location();
    if(next.location.find(name)==std::wstring::npos){
        removeView(target);
        pane.message="Cannot open results";
        changingView=false;
        return false;
    }
    next.file=target;
    auto previous=std::move(view.file);
    view=std::move(next);
    scoreColumn.hidden=false;
    scoreColumn.position=0;
    search_tags::setResultTag({view.caption,closeResults},!restoring);
    setOrder(track+1);
    removeView(previous);
    changingView=false;
    return true;
}
bool restore(const std::shared_ptr<const Result>& result,const std::wstring& location,const std::wstring& address){
    if(!result)return false;
    auto target=resultFile();
    std::ofstream out(target,std::ios::binary);
    out.write(result->files.data(),result->files.size());
    out.close();
    if(!out){
        std::error_code ec;
        fs::remove(target,ec);
        pane.message="Cannot create the result view.";
        return false;
    }
    View next;
    next.label=location;
    next.original=address;
    next.caption=result->caption;
    next.sort=result->sort;
    next.scores=result->scores;
    next.snapshot=result;
    auto name=fs::u8path(silence::utf8(address));
    if(name.extension()==".ReaperFileList")next.database=resource/"MediaDB"/name;
    return show(std::move(next),target,true);
}
void display(){
    auto& job=pane.worker.job;
    auto target=resultFile();
    std::error_code ec;
    if(!fs::copy_file(job/"result",target,fs::copy_options::none,ec)){
        pane.message="Cannot create the result view.";
        return;
    }
    View next;
    if(active()){
        next.original=view.original;
        next.label=view.label;
        next.database=view.database;
        next.sort=view.sort;
    }else{
        next.label=rows->location();
        next.original=resolveAddress?resolveAddress():next.label;
        next.database=currentDatabase();
        if(!next.database.empty() && next.database.parent_path()==resource/"MediaDB")
            next.original=audition::decode(next.database.filename().u8string().c_str());
        next.sort=order();
#ifndef _WIN32
        if(!next.sort)next.sort=GetPrivateProfileInt("reaper_explorer","sort",1,config.string().c_str());
#endif
        if(!next.sort || std::abs(double(next.sort))>512)next.sort=1;
    }
    std::ifstream file(job/"scores");
    for(std::string line;std::getline(file,line);){
        auto tab=line.find('\t');
        if(tab!=line.npos)next.scores.emplace_back(line.substr(0,tab),line.substr(tab+1));
    }
    auto& caption=next.caption;
    if(!pane.combine && !pane.prompt.empty()){
        caption=L"Text search: "+audition::decode(pane.prompt.c_str());
    }else{
        caption=pane.combine?L"Audio + text: ":L"Similarity: ";
        if(pane.selected()==1){
            for(auto& ref:pane.refs)if(ref.selected)caption+=ref.label();
        }else caption+=std::to_wstring(pane.selected())+(pane.matchAll?L" · all":L" · any");
        if(pane.combine)caption+=L" · "+audition::decode(pane.prompt.c_str());
    }
    show(std::move(next),target,false);
}
}

bool handleListNotification(const NMHDR* notification){
    if(!results::active() || readingRank)return false;
    if(notification->code==LVN_COLUMNCLICK){
        auto& click=*reinterpret_cast<const NMLISTVIEW*>(notification);
        if(scoreColumn.index<0 || click.iSubItem!=scoreColumn.index)return false;
        SendMessage(pane.owner,WM_COMMAND,sortCommand+track,0);
        return true;
    }
#ifdef _WIN32
    if(notification->code==LVN_GETDISPINFOW)
        return fillCell(reinterpret_cast<const NMLVDISPINFOW*>(notification)->item);
    if(notification->code==LVN_GETDISPINFOA)
        return fillCell(reinterpret_cast<const NMLVDISPINFOA*>(notification)->item);
#else
    if(notification->code==LVN_GETDISPINFO)
        return fillCell(reinterpret_cast<const NMLVDISPINFO*>(notification)->item);
#endif
    return false;
}
}
