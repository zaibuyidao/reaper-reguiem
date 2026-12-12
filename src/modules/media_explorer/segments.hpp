#pragma once
#include "silence.hpp"
#include <algorithm>
namespace media {
struct Block {
    silence::Span span;
    int left,right;
};
inline std::vector<Block> project(const silence::Analysis* analysis, int minimumMs,bool reversed,
                                  double origin,double width,int pixels) {
    if(!analysis || !(width>0) || pixels<=0) return {};
    auto pixel=[=](double f) {
        return static_cast<int>(std::clamp(((reversed?1-f:f)-origin)/width*pixels,0.,double(pixels)));
    };
    std::vector<Block> result;
    const double first=reversed?1.-origin-width:origin;
    const double last=reversed?1.-origin:origin+width;
    const auto& gaps=analysis->gaps;
    auto gap=std::upper_bound(gaps.begin(),gaps.end(),first,
        [](double value,const silence::Span& span){return value<span.end;});
    double begin=gap==gaps.begin()?0:std::prev(gap)->end;
    while(begin<last) {
        const double end=gap==gaps.end()?1:gap->begin;
        if(end>first && end>begin && silence::Span{begin,end}.atLeast(analysis->seconds,minimumMs)) {
            const int left=pixel(reversed?end:begin), right=pixel(reversed?begin:end);
            if(left<right) result.push_back({{begin,end},left,right});
        }
        if(gap==gaps.end()) break;
        begin=gap++->end;
    }
    return result;
}
}
