#pragma once
#include "silence.hpp"
#include <algorithm>

namespace media {
struct Block { int left,right; };

// The preview uses the media item background, independently of the window
// appearance. Use a subtle light tint only on genuinely dark waveforms.
struct SilenceStyle { int gray,fillAlpha,edgeAlpha; };
inline SilenceStyle silenceStyle(int red,int green,int blue) {
    return 30*red+59*green+11*blue<10500 ? SilenceStyle{255,42,105} : SilenceStyle{0,64,120};
}

// Project only the gaps that playback skips. Audio is the unshaded space
// between those gaps, including any pauses shorter than the minimum.
struct SegmentView {
    const silence::Analysis& analysis;
    int minimumMs;
    bool reversed;
    double origin,width;
    int pixels;

    std::vector<Block> silenceBlocks() const {
        std::vector<Block> blocks;
        if(!(width>0) || pixels<=0) return blocks;
        const double first=reversed?1.-origin-width:origin;
        const double last=reversed?1.-origin:origin+width;
        const auto& gaps=analysis.gaps;
        auto gap=std::upper_bound(gaps.begin(),gaps.end(),first,
            [](double value,const silence::Span& span){return value<span.end;});
        for(;gap!=gaps.end() && gap->begin<last;++gap) {
            if(!skipped(*gap)) continue;
            const int left=pixel(reversed?gap->end:gap->begin);
            const int right=pixel(reversed?gap->begin:gap->end);
            if(left<right) blocks.push_back({left,right});
        }
        return blocks;
    }

    std::optional<silence::Span> audioAt(int x) const {
        if(!(width>0) || x<0 || x>=pixels) return {};
        // Match the exact [left,right) pixels used for painting. Search the
        // full source so a zoomed view never truncates the dragged range.
        auto passed=[&](double f){return reversed?pixel(f)>x:pixel(f)<=x;};
        const auto& gaps=analysis.gaps;
        auto next=std::partition_point(gaps.begin(),gaps.end(),
            [&](const silence::Span& gap){return passed(gap.end);});
        auto prev=next;
        while(next!=gaps.end() && !skipped(*next)) ++next;
        if(next!=gaps.end() && passed(next->begin)) return {};
        while(prev!=gaps.begin() && !skipped(*std::prev(prev))) --prev;
        return silence::Span{prev==gaps.begin()?0.:std::prev(prev)->end,
                             next==gaps.end()?1.:next->begin};
    }
private:
    bool skipped(const silence::Span& gap) const {
        return gap.atLeast(analysis.seconds,minimumMs);
    }
    int pixel(double f) const {
        return static_cast<int>(std::clamp(((reversed?1-f:f)-origin)/width*pixels,0.,double(pixels)));
    }
};
}
