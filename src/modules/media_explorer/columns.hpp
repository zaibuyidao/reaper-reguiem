#pragma once
#include "options.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace media {
// Logical subitems are appended after all REAPER columns. Only their display
// positions move; no native subitem or native command ID is allocated here.
struct ExtraColumn {
    const char* name;
    const char* visibilityKey;
    const char* widthKey;
    const char* orderKey;
    unsigned command;
    int initialWidth,initialPosition;
    bool initiallyHidden;
    bool hidden=initiallyHidden;
    int index=-1,position=-1,width=0,lastPosition=-1;
    std::string menuLabel() const {
        std::string title=name;
        if(!title.empty())title.front()=char(std::tolower(static_cast<unsigned char>(title.front())));
        return "Show "+title+" column";
    }
};
inline std::array<ExtraColumn,2> extras{{
    {"Waveform","Hidden","WidthDIP","DisplayOrder",toggleWaveformId,144,0,false},
    {"Artwork","ArtworkHidden","ArtworkWidthDIP","ArtworkDisplayOrder",toggleArtworkId,48,1,true}
}};
inline auto& waveform=extras[0];
inline auto& artwork=extras[1];
// Only persistent columns belong in the Show menus. A view can register
// additional columns with stable addresses for the native header markers.
inline auto listColumns=[]{
    std::vector<ExtraColumn*> columns;
    for(auto& column:extras)columns.push_back(&column);
    return columns;
}();
inline void registerViewColumn(ExtraColumn& column){
    if(std::find(listColumns.begin(),listColumns.end(),&column)==listColumns.end())
        listColumns.push_back(&column);
}
inline void unregisterViewColumn(ExtraColumn& column){
    auto it=std::find(listColumns.begin()+extras.size(),listColumns.end(),&column);
    if(it!=listColumns.end())listColumns.erase(it);
}
inline bool fileGrid{};

inline bool anyColumn(){return std::any_of(listColumns.begin(),listColumns.end(),[](auto c){return c->index>=0;});}
inline ExtraColumn* extensionAt(int index){
    if(index>=0)for(auto c:listColumns)if(c->index==index)return c;
    return nullptr;
}
template<class Matches>
inline bool columnsMatch(Matches matches){
    for(auto c:listColumns)if(c->hidden?c->index>=0:!matches(*c))return false;
    return true;
}
inline void loadColumns(const char* (*read)(const char*,const char*)) {
    auto value=[&](const char* key,int fallback) {
        auto s=read && key?read("Requiem",key):nullptr;
        return s && *s?std::atoi(s):fallback;
    };
    fileGrid=value(fileGridKey,0)!=0;
    for(auto column:listColumns) {
        auto& c=*column;
        c.hidden=value(c.visibilityKey,c.initiallyHidden)!=0;
        c.width=value(c.widthKey,c.initialWidth);
        if(c.width<16 || c.width>1600)c.width=c.initialWidth;
        c.position=std::max(0,value(c.orderKey,c.initialPosition));
    }
}
inline auto insertionOrder() {
    auto result=listColumns;
    // View columns are inserted last, without shifting saved positions.
    std::stable_sort(result.begin(),result.begin()+extras.size(),
                     [](auto a,auto b){return a->position<b->position;});
    return result;
}
// Native Media Explorer "Image" metadata. Use its existing comparator, so
// sorting also moves selection, preview and drag targets in the host.
constexpr int imageSubitem=24;
constexpr unsigned nativeSortImage=10070000+imageSubitem;
}
