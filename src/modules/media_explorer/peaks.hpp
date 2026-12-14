#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

namespace requiem {

struct PeakBin { float low = 0, high = 0; };
struct Waveform {
    double seconds = 0;
    // A sidecar describes sample buckets. Zero means SDK-exact duration.
    double durationError = 0;
    std::vector<PeakBin> bins;
    uint64_t revision = 0;
};

inline PeakBin peakRange(const Waveform& wave,int x,int width) {
    if(wave.bins.empty() || x<0 || x>=width)return {};
    size_t a=x*wave.bins.size()/width;
    const size_t b=std::max(a+1,(x+1)*wave.bins.size()/width);
    PeakBin range;
    for(;a<b;++a){
        range.low=std::min(range.low,wave.bins[a].low);
        range.high=std::max(range.high,wave.bins[a].high);
    }
    return {std::max(-1.f,range.low),std::min(1.f,range.high)};
}

struct PeakCacheStats {
    uint64_t sourcesOpened = 0, builds = 0, completed = 0, failures = 0;
    uint64_t sidecarReads = 0, evictions = 0;
    uint64_t stagedCopies = 0, stagingSkipped = 0;
    size_t entries = 0;
    bool copying = false;
};

// All methods, including teardown, belong to the main REAPER thread. The
// pointer returned by find() stays valid until the next mutating operation.
class PeakCache {
public:
    PeakCache();
    ~PeakCache();
    PeakCache(const PeakCache&) = delete;
    PeakCache& operator=(const PeakCache&) = delete;
    bool init(void* (*getFunc)(const char*));
    void setVisible(const std::vector<std::wstring>& paths) {
        if(rows_!=paths){rows_=paths; refresh(true);}
    }
    // Keep the preview first even when the file list scrolls or is hidden.
    void setPreview(const std::wstring& path) {
        if(preview_!=path){preview_=path; refresh(false);}
    }
    bool tick();
    const Waveform* find(const std::wstring& path) const;
    PeakCacheStats stats() const;
    void shutdown();
private:
    std::vector<std::wstring> rows_;
    std::wstring preview_;
    void setWanted(const std::vector<std::wstring>& paths,bool rowsChanged);
    void refresh(bool rowsChanged) {
        if(preview_.empty())return setWanted(rows_,rowsChanged);
        std::vector<std::wstring> paths{preview_};
        for(const auto& path:rows_)if(path!=preview_)paths.push_back(path);
        setWanted(paths,rowsChanged);
    }
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace requiem
