#ifdef _WIN32
#include <windows.h>
#endif
#include "saved_searches.hpp"
#include "saved_search_store.hpp"
#include "browser_tabs.hpp"
#include "preview_io.hpp"
#include "preview_path.hpp"
#include "right_sidebar.hpp"
#include "rows.hpp"
#include "search_tags.hpp"
#include "silence.hpp"
#include "similarity.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace media::saved_searches {
namespace {
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr char key[]="EnableSavedSearches";
bool shown=true,loaded{},readError{};
HWND owner{};
requiem::RowResolver* rows{};
std::filesystem::path file;
std::vector<Entry> entries;
int selected=-1;
bool (*input)(const char*,int,const char*,char*,int){};
void (*setSetting)(const char*,const char*,const char*,bool){};
Clock::time_point checkAt{};
std::wstring location,query;

int message(const char* text,int buttons=MB_OK){
#ifdef _WIN32
    return MessageBoxW(owner,audition::decode(text).c_str(),L"Save Searches",buttons);
#else
    return MessageBox(owner,text,label,buttons);
#endif
}
bool valid(int i){return owner && shown && i>=0 && i<count();}
std::wstring description(const Entry& entry){
    const auto& f=entry.search.filter;
    std::wstring text=entry.search.text;
    if(text.empty())text=f.prefix()+f.search;
    if(text.empty())text=f.ucs.label;
    if(text.empty())text=f.metadata.label;
    if(text.empty())text=f.path;
    if(text.empty() && entry.similar.result)text=entry.similar.result->caption;
    return text.empty()?L"All files":text;
}
bool commit(std::vector<Entry> next,int index){
    if(!save(file,next)){
        message("Could not write Requiem/Data/SavedSearches.json. Your previous list is unchanged.");
        return false;
    }
    entries=std::move(next);
    selected=index;
    refresh();
    return true;
}
void track(){
    location=rows->location();
    query=rows->search();
    checkAt=Clock::now()+250ms;
}
search_tags::State filterFor(const Entry& entry){
    auto state=entry.search;
    // Without chips, submit the full expression in REAPER's native search box.
    if(!search_tags::enabled() && state.scoped)state.text=state.filter.query();
    return state;
}
}

void init(reaper_plugin_info_t* info,const char* resourcePath,requiem::RowResolver& resolver){
    rows=&resolver;
    file=std::filesystem::u8path(resourcePath)/"Requiem"/"Data"/"SavedSearches.json";
    input=reinterpret_cast<decltype(input)>(info->GetFunc("GetUserInputs"));
    setSetting=reinterpret_cast<decltype(setSetting)>(info->GetFunc("SetExtState"));
    auto get=reinterpret_cast<const char*(*)(const char*,const char*)>(info->GetFunc("GetExtState"));
    auto value=get?get("Requiem",key):nullptr;
    shown=!value || *value!='0';
}
bool enabled(){return shown;}
void toggle(){
    shown=!shown;
    if(setSetting)setSetting("Requiem",key,shown?"1":"0",true);
    if(!shown)reset();
}
void open(HWND explorer){
    owner=explorer;
    if(loaded || readError)return;
    loaded=load(file,entries);
    readError=!loaded;
    if(readError)message("Could not read Requiem/Data/SavedSearches.json. The file will not be overwritten.");
}
void cancelRecall(){
    if(selected<0)return;
    selected=-1;
    refresh();
}
void reset(){
    detach();
    owner=nullptr;
    selected=-1;
    loaded=readError=false;
    entries.clear();
}
int count(){return int(entries.size());}
int current(){return selected;}
std::wstring title(int i){
    const auto& entry=entries[i];
    return entry.alias.empty()?description(entry):entry.alias;
}
std::wstring detail(int i){
    const auto& entry=entries[i];
    auto text=entry.location;
    if(!entry.alias.empty())text+=L" · "+description(entry);
    return text;
}
void add(){
    if(!owner || !loaded)return;
    Entry entry;
    entry.location=rows->location();
    entry.address=rows->address();
    entry.search=search_tags::capture();
    if(search_tags::hasResultView()){
        // Similarity lists use temporary database files. Keep the completed
        // result and original library, never a reference to the temporary file.
        similarity::capture(entry.similar,entry.location,entry.address);
        if(!entry.similar.result){
            message("The current Similarity result is unavailable.");
            return;
        }
    }
    if(entry.address.empty()){
        message("Open a database or folder before saving a search.");
        return;
    }
    auto next=entries;
    next.push_back(std::move(entry));
    int index=count();
    if(commit(std::move(next),index))track();
}
void recall(int i){
    if(!valid(i))return;
    auto& entry=entries[i];
    browser_tabs::searchRecalled();
    preview_path::cancelNavigation();
    if(entry.similar.result || search_tags::hasResultView()){
        similarity::suspend();
        bool result=similarity::restore(entry.similar,entry.location,entry.address);
        if(!result)preview_path::restoreLocation(owner,entry.location,entry.address);
        similarity::finishSwitch();
        if(entry.similar.result && !result){
            message("Could not restore the saved Similarity results.");
            return;
        }
    }else preview_path::restoreLocation(owner,entry.location,entry.address);
    if(!entry.similar.result && rows->location()!=entry.location && rows->address()!=entry.address){
        cancelRecall();
        message("Could not open the saved database or folder.");
        return;
    }
    search_tags::restore(owner,filterFor(entry));
    right_sidebar::invalidateRows();
    selected=i;
    track();
    refresh();
}
void update(HWND explorer){
    if(owner!=explorer || !valid(selected) || Clock::now()<checkAt)return;
    checkAt=Clock::now()+200ms;
    // The user may immediately edit or clear the recalled search.
    if(rows->location()!=location || rows->search()!=query)cancelRecall();
}
void rename(int i){
    if(!valid(i) || !input)return;
    char value[1024]{};
    std::snprintf(value,sizeof(value),"%s",silence::utf8(entries[i].alias).c_str());
    auto host=owner;
    if(!input("Rename Saved Search",1,"Alias (blank for original):,extrawidth=100",value,sizeof(value)) ||
       owner!=host || !valid(i))return;
    auto next=entries;
    next[i].alias=audition::decode(value);
    commit(std::move(next),selected);
}
void remove(int i){
    if(!valid(i))return;
    auto host=owner;
    if(message("Delete this saved search?",MB_YESNO)!=IDYES || host!=owner || !valid(i))return;
    auto next=entries;
    next.erase(next.begin()+i);
    commit(std::move(next),selected==i?-1:selected-(selected>i));
}
void move(int from,int to){
    if(!valid(from) || !valid(to) || from==to)return;
    auto next=entries;
    if(from<to)std::rotate(next.begin()+from,next.begin()+from+1,next.begin()+to+1);
    else std::rotate(next.begin()+to,next.begin()+from,next.begin()+from+1);
    int active=selected;
    if(active==from)active=to;
    else if(from<active && active<=to)--active;
    else if(to<=active && active<from)++active;
    commit(std::move(next),active);
}
}
