#pragma once
#include <algorithm>
#include <sstream>
#include <string>

namespace sound_search {
// Store the two panes separately so automatic expansion never enlarges
// the empty window. A zero result height means fit the generated rows.
struct PanelSize {
    int width{},input{},results{};
    std::string encode(int baseWidth,int baseHeight) const{
        return std::to_string(width)+" "+std::to_string(input)+" "+std::to_string(results)+" "+
               std::to_string(baseWidth)+" "+std::to_string(baseHeight);
    }
    static PanelSize restore(const char* value,int baseWidth,int baseHeight,
                             int minWidth,int minInput,int maxWidth,int maxInput){
        int w{},h{},rows{},oldWidth{},oldHeight{};
        std::istringstream data(value?value:"");
        if(!(data>>w>>h>>rows>>oldWidth>>oldHeight) || w<=0 || h<=0 || rows<0 ||
           oldWidth<=0 || oldHeight<=0)return {minWidth,minInput,0};
        // Dialog units track the host font and DPI. Round only after scaling.
        auto scale=[](int px,int base,int old,int low,int high){
            auto scaled=(1LL*px*base+old/2)/old;
            return int(std::clamp<long long>(scaled,low,std::max(low,high)));
        };
        return {scale(w,baseWidth,oldWidth,minWidth,maxWidth),
                scale(h,baseHeight,oldHeight,minInput,maxInput),
                scale(rows,baseHeight,oldHeight,0,maxInput)};
    }
};
}
