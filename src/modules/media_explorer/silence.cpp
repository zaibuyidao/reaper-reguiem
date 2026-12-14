#include <system_error>
#include "files.hpp"
#include "reaper_plugin.h"
#include "silence.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace silence {
namespace {
// Match the preview's definition of silence across every source channel.
constexpr double minimumSilence=.005;
int thresholdDb=-90;
constexpr size_t retainedFiles=128;
PCM_source* (*openSource)(const char*,bool){};
void (*destroySource)(PCM_source*){};

bool samePath(const std::wstring& a,const std::wstring& b) {
    return compare(a,b)==0;
}
struct PathLess {
    bool operator()(const std::wstring& a,const std::wstring& b) const {
        return compare(a,b)<0;
    }
};
auto nextGap(const std::vector<Span>& gaps,double fraction) {
    return std::upper_bound(gaps.begin(),gaps.end(),fraction,
        [](double value,const Span& gap){return value<gap.begin;});
}
struct Entry { Result result; uint64_t used; };
std::map<std::wstring,Entry,PathLess> cache;
std::wstring preview, scanning;
std::vector<Span> progress;
double progressSeconds{};
uint64_t sequence{};
std::mutex mutex;
std::condition_variable ready;
std::thread worker;
bool quit{}, scanningInvalid{};

bool continueScan(const std::wstring& path) {
    return !quit && !scanningInvalid && samePath(preview,path);
}
void prune() {
    while(cache.size()>retainedFiles) {
        auto victim=cache.end();
        for(auto it=cache.begin();it!=cache.end();++it) {
            if(samePath(it->first,preview)) continue;
            if(victim==cache.end() || it->second.used<victim->second.used) victim=it;
        }
        if(victim==cache.end()) return;
        cache.erase(victim);
    }
}
struct Scanned { Result result; bool cancelled{}; };
Scanned scan(const std::wstring& path,int db) {
    const double silenceAmplitude=std::pow(10.,db/20.);
    const auto stamp=fileStamp(path);
    if(!stamp) return {};
    const auto file=utf8(path);
    if(file.empty()) return {};
    std::unique_ptr<PCM_source,decltype(destroySource)> source(openSource(file.c_str(),false),destroySource);
    if(!source || !source->IsAvailable()) return {};
    const double rate=source->GetSampleRate(), seconds=source->GetLength();
    const int channels=source->GetNumChannels();
    if(!std::isfinite(rate) || rate<1 || rate>1000000 || channels<1 || channels>128 ||
       !std::isfinite(seconds) || seconds<=0 || seconds*rate>=double(INT64_MAX)) return {};
    const auto total=static_cast<int64_t>(std::llround(seconds*rate));
    if(total<1) return {};
    auto analysis=std::make_shared<Analysis>();
    analysis->seconds=double(total)/rate;
    analysis->stamp=*stamp;
    constexpr int blockFrames=8192;
    std::vector<ReaSample> buffer(size_t(blockFrames)*channels);
    int64_t start=-1;
    const auto minimum=static_cast<int64_t>(std::ceil(rate*minimumSilence));
    auto closeSpan=[&](int64_t end) {
        if(start>=0 && end-start>=minimum) analysis->gaps.push_back({double(start)/total,double(end)/total});
        start=-1;
    };
    size_t published=0;
    for(int64_t offset=0;offset<total;) {
        {
            std::lock_guard lock(mutex);
            if(!continueScan(path)) return {{},true};
        }
        PCM_source_transfer_t block{};
        block.time_s=double(offset)/rate;
        block.samplerate=rate;
        block.nch=channels;
        block.length=static_cast<int>(std::min<int64_t>(blockFrames,total-offset));
        block.samples=buffer.data();
        source->GetSamples(&block);
        if(block.samples_out<1 || block.samples_out>block.length) return {};
        const auto* sample=buffer.data();
        for(int frame=0;frame<block.samples_out;++frame,sample+=channels) {
            const bool silent=std::all_of(sample,sample+channels,
                [silenceAmplitude](ReaSample value){return std::abs(value)<=silenceAmplitude;});
            if(silent && start<0) start=offset+frame;
            if(!silent && start>=0) closeSpan(offset+frame);
        }
        offset+=block.samples_out;
        if(offset==total) closeSpan(total);
        if(published!=analysis->gaps.size()) {
            std::lock_guard lock(mutex);
            if(!continueScan(path)) return {{},true};
            progressSeconds=analysis->seconds;
            progress.insert(progress.end(),analysis->gaps.begin()+published,analysis->gaps.end());
            published=analysis->gaps.size();
        }
    }
    const auto current=fileStamp(path);
    return current && *stamp==*current ? Scanned{std::move(analysis)} : Scanned{};
}
void run() {
    backgroundPriority();
    for(;;) {
        std::wstring path;
        int db;
        {
            std::unique_lock lock(mutex);
            ready.wait(lock,[]{return quit || (!preview.empty() && !cache.count(preview));});
            if(quit) return;
            path=preview;
            db=thresholdDb;
            scanning=path;
            scanningInvalid=false;
        }
        Scanned outcome;
        try { outcome=scan(path,db); } catch(...) {
            // Preserve ordinary waveform display and preview for unsupported sources.
        }
        std::lock_guard lock(mutex);
        if(!outcome.cancelled && !scanningInvalid && !quit) {
            cache.emplace(path,Entry{std::move(outcome.result),++sequence});
            prune();
        }
        progress.clear();
        scanning.clear();
    }
}
void wake() {
    if(!worker.joinable() && !quit && openSource && destroySource) {
        try { worker=std::thread(run); } catch(const std::system_error&) { return; }
    }
    ready.notify_one();
}
}

void init(void* (*getFunc)(const char*)) {
    openSource=reinterpret_cast<decltype(openSource)>(getFunc("PCM_Source_CreateFromFileEx"));
    destroySource=reinterpret_cast<decltype(destroySource)>(getFunc("PCM_Source_Destroy"));
}
void shutdown() {
    {
        std::lock_guard lock(mutex);
        quit=true;
        ready.notify_one();
    }
    if(worker.joinable()) worker.join();
    std::lock_guard lock(mutex);
    cache.clear();
    preview.clear();
    quit=false;
}
void setThresholdDb(int db) {
    std::lock_guard lock(mutex);
    if(db==thresholdDb) return;
    thresholdDb=db;
    // Both completed gaps and the in-flight prefix belong to the old level.
    // Keep the current preview so the worker reanalyses just that source.
    scanningInvalid=true;
    progress.clear();
    cache.clear();
    if(!preview.empty()) wake();
}
void setPreview(const std::wstring& path) {
    std::lock_guard lock(mutex);
    if(samePath(preview,path)) return;
    preview=path;
    if(!preview.empty()) wake();
}
Result find(const std::wstring& path) {
    std::lock_guard lock(mutex);
    const auto it=cache.find(path);
    if(it==cache.end()) return {};
    it->second.used=++sequence;
    return it->second.result;
}
std::optional<Span> gapAt(const std::wstring& path,double fraction,int minimumMs) {
    std::lock_guard lock(mutex);
    const auto it=cache.find(path);
    const auto* gaps=it!=cache.end() && it->second.result ? &it->second.result->gaps :
        !scanningInvalid && samePath(scanning,path) ? &progress : nullptr;
    if(!gaps) return {};
    const auto next=nextGap(*gaps,fraction);
    if(next==gaps->begin() || fraction>=std::prev(next)->end) return {};
    const auto gap=*std::prev(next);
    const double seconds=gaps==&progress?progressSeconds:it->second.result->seconds;
    if(!gap.atLeast(seconds,minimumMs)) return {};
    return gap;
}
void invalidate(const std::wstring& path) {
    std::lock_guard lock(mutex);
    cache.erase(path);
    if(samePath(scanning,path)) scanningInvalid=true;
    wake();
}
}
