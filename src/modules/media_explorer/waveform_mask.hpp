#pragma once
#include "peaks.hpp"
#include <list>
#include <unordered_map>

namespace requiem {

// Only coverage is cached. The host supplies the current foreground color,
// selection background and cursor independently on every paint.
struct WaveformMask {
    int width{},height{},axisRadius{};
    std::vector<uint8_t> alpha;

    static void init(void* (*get)(const char*));
    static WaveformMask render(const Waveform&,int w,int h);
};

// PeakCache assigns a unique revision to each decoded envelope. Keep only
// its most recent size, even while the user is dragging the column boundary.
class WaveformMasks {
    static constexpr size_t maxBytes=16*1024*1024,maxEntries=4096;
    struct Entry { uint64_t revision; WaveformMask mask; };
    std::list<Entry> recent;
    std::unordered_map<uint64_t,std::list<Entry>::iterator> index;
    size_t bytes{};
public:
    void clear(){index.clear();recent.clear();bytes=0;}
    // Consume immediately on the UI thread, before the next cache lookup.
    const WaveformMask* get(const Waveform* wave,int w,int h){
        if(!wave)return nullptr;
        auto it=index.find(wave->revision);
        if(it!=index.end()){
            auto row=it->second;
            if(row->mask.width==w && row->mask.height==h){
                recent.splice(recent.begin(),recent,row);
                return &row->mask;
            }
            bytes-=row->mask.alpha.size();
            recent.erase(row);
            index.erase(it);
        }
        auto mask=WaveformMask::render(*wave,w,h);
        if(mask.alpha.empty())return nullptr;
        const size_t needed=mask.alpha.size();
        while(bytes+needed>maxBytes || recent.size()>=maxEntries){
            bytes-=recent.back().mask.alpha.size();
            index.erase(recent.back().revision);
            recent.pop_back();
        }
        recent.push_front({wave->revision,std::move(mask)});
        index.emplace(wave->revision,recent.begin());
        bytes+=needed;
        return &recent.front().mask;
    }
};
}
