#pragma once
#include "suggestions.hpp"
#include <algorithm>
#include <utility>

namespace sound_search {
// Measured in the host font. Reflow never changes the selected terms or
// their order in the search expression.
struct Choice {
    Suggestion value;
    bool selected{};
    int x{},width{},line{};
};
struct Choices {
    std::vector<Choice> items;
    int lines{},first{},cursor=-1;
    static constexpr int autoRows=6;
    int pageSize=autoRows;
    static int inset(int pitch){return std::max(2,pitch/11);}
    void assign(Suggestions values){
        *this={};
        for(auto& value:values){
            auto group=std::find_if(items.rbegin(),items.rend(),[&](const Choice& c){
                return c.value.group==value.group;
            });
            auto pos=group==items.rend()?items.end():group.base();
            items.insert(pos,Choice{std::move(value)});
        }
    }
    template<class Measure>
    void layout(int width,int pitch,Measure measure){
        lines=0;
        int start=pitch*2,gap=2*inset(pitch);
        // Leave room for two round ends, even on single-letter keywords.
        int minWidth=(pitch-gap)*3/2;
        for(const auto& c:items)start=std::max(start,measure(c.value.group)+pitch/2);
        start=std::min(start,width/3);
        int end=std::max(start+1,width-pitch/2);
        int x=start;
        std::string last;
        for(auto& c:items){
            c.width=std::min(end-start,std::max(minWidth,measure(c.value.keywords)+pitch*2/3));
            if(!lines || c.value.group!=last || x+c.width>end){
                ++lines;
                x=start;
            }
            last=c.value.group;
            c.line=lines-1;
            c.x=x;
            x+=c.width+gap;
        }
        scroll(0);
    }
    void setPageSize(int rows){
        pageSize=std::max(1,rows);
        scroll(0);
    }
    int visible() const{return std::min(pageSize,lines);}
    void scroll(int step){
        first=std::clamp(first+step,0,std::max(0,lines-pageSize));
    }
    void focus(int index){
        if(items.empty())return;
        cursor=std::clamp(index,0,int(items.size())-1);
        auto line=items[cursor].line;
        if(line<first)first=line;
        if(line>=first+pageSize)first=line-pageSize+1;
    }
    void toggle(int index){
        if(index<0 || index>=int(items.size()))return;
        focus(index);
        items[index].selected=!items[index].selected;
    }
    std::vector<std::string> selected() const{
        std::vector<std::string> terms;
        for(const auto& item:items)if(item.selected)terms.push_back(item.value.keywords);
        return terms;
    }
};
}
