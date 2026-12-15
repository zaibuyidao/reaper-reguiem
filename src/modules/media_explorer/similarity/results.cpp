#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#endif
#include "panel.hpp"
#include "columns.hpp"
#include "artwork_catalog.hpp"
#include "preview_path.hpp"
#include "preview_io.hpp"
#include "rows.hpp"
#include "search_tags.hpp"
#include "silence.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <type_traits>

namespace media::similarity {
namespace {
using Clock=std::chrono::steady_clock;
requiem::RowResolver* rows{};
fs::path resource,config;
ExtraColumn scoreColumn{"Similarity",nullptr,"SimilarityWidthDIP","SimilarityOrder",0,85,0,true};
bool changingView{};
struct View {
    std::wstring original,location;
    fs::path database,file;
    int sort{};
    std::vector<std::pair<std::string,std::string>> scores;
} view;
constexpr int track=22;
constexpr unsigned sortCommand=10070000;

// REAPER sorts the temporary list by its rank in Track #. Intercept display
// text only, so the user still sees the original track number and score.
int order(){
#ifdef _WIN32
    auto header=ListView_GetHeader(GetDlgItem(pane.owner,1001));
    for(int i=0;i<Header_GetItemCount(header);++i){
        HDITEMW item{};item.mask=HDI_FORMAT;
        if(Header_GetItem(header,i,&item) && (item.fmt&(HDF_SORTUP|HDF_SORTDOWN)))
            return (i+1)*((item.fmt&HDF_SORTDOWN)?-1:1);
    }
#endif
    return 0;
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
void leave(bool restoreLocation){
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
    removeView(old.file);
    changingView=false;
    pane.redraw();
}
}

namespace results {
void init(requiem::RowResolver& resolver,const fs::path& resources,const fs::path& ini){
    rows=&resolver;
    resource=resources;
    config=ini;
    registerViewColumn(scoreColumn);
}
void shutdown(){
    unregisterViewColumn(scoreColumn);
    rows=nullptr;
}
bool active(){return !view.location.empty();}
bool switching(){return changingView;}
void close(){leave(true);}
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
        auto name=fs::u8path(silence::utf8(rows->location())).filename();
        if(name.extension()==".ReaperFileList")return resource/"MediaDB"/name;
    }
    return {};
}
void display(){
    auto& job=pane.worker.job;
    auto target=resource/"MediaDB"/("Requiem Similarity "+std::to_string(Clock::now().time_since_epoch().count())+".ReaperFileList");
    std::error_code ec;
    fs::create_directories(target.parent_path(),ec);
    if(!fs::copy_file(job/"result",target,fs::copy_options::none,ec)){
        pane.message="Cannot create the result view.";
        return;
    }
    View next;
    if(active()){
        next.original=view.original;
        next.database=view.database;
        next.sort=view.sort;
    }else{
        next.original=rows->location();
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
    // Keep the current scores and tag until REAPER has opened the replacement.
    changingView=true;
    auto name=audition::decode(target.filename().u8string().c_str());
    preview_path::navigate(pane.owner,name);
    next.location=rows->location();
    if(next.location.find(name)==std::wstring::npos){
        removeView(target);
        pane.message="Cannot open results";
        changingView=false;
        return;
    }
    next.file=target;
    auto previous=std::move(view.file);
    view=std::move(next);
    scoreColumn.hidden=false;
    scoreColumn.position=0;
    std::wstring caption;
    if(!pane.combine && !pane.prompt.empty()){
        caption=L"Text search: "+audition::decode(pane.prompt.c_str());
    }else{
        caption=pane.combine?L"Audio + text: ":L"Similarity: ";
        if(pane.selected()==1){
            for(auto& ref:pane.refs)if(ref.selected)caption+=ref.label();
        }else caption+=std::to_wstring(pane.selected())+(pane.matchAll?L" · all":L" · any");
        if(pane.combine)caption+=L" · "+audition::decode(pane.prompt.c_str());
    }
    search_tags::setResultTag({std::move(caption),closeResults});
    setOrder(track+1);
    removeView(previous);
    changingView=false;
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
