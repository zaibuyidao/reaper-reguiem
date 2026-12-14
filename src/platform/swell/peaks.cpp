#include "peaks.hpp"
#include "files.hpp"
#include "reaper_plugin.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <map>
#include <chrono>

namespace requiem {
// Decode through the host without creating or modifying peak files beside the media.
struct PeakCache::Impl {
    PCM_source* (*open)(const char*,bool){};
    void (*destroy)(PCM_source*){};
    using Time=std::chrono::steady_clock;
    struct Entry {
        std::optional<silence::FileStamp> stamp;
        std::shared_ptr<Waveform> data;
        Time::time_point checked{};
        uint64_t used{};
    };
    std::map<std::wstring,Entry> cache;
    std::vector<std::wstring> wanted;
    Time::time_point loadAfter{};
    std::wstring priority;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable ready;
    bool stop{}, changed{};
    uint64_t clock{};
    PeakCacheStats stats;
    std::vector<std::shared_ptr<Waveform>> held;
    bool visible(const std::wstring& path) const {
        return std::find(wanted.begin(),wanted.end(),path)!=wanted.end();
    }
    std::shared_ptr<Waveform> build(const std::wstring& path,bool& interrupted) {
        std::unique_ptr<PCM_source,decltype(destroy)> src(open(silence::utf8(path).c_str(),false),destroy);
        if(!src || !src->IsAvailable()) return {};
        int channels=src->GetNumChannels();
        double seconds=src->GetLength(), rate=src->GetSampleRate();
        if(!(rate>0 && rate<=1000000 && seconds*rate>=1 && seconds*rate<1e14) ||
           channels<1 || channels>128) return {};
        const int64_t total=std::llround(rate*seconds);
        auto result=std::make_shared<Waveform>();
        result->seconds=seconds;
        result->bins.resize(1024);
        std::vector<ReaSample> data(8192*channels);
        for(int64_t off=0;off<total;) {
            {
                std::lock_guard guard(mutex);
                // Yield a long background decode at a block boundary. It is
                // still eligible for the next pass, not a failed cache entry.
                if(stop || !visible(path) || (!priority.empty() && priority!=path)){
                    interrupted=true;
                    return {};
                }
            }
            PCM_source_transfer_t block{};
            block.time_s=off/rate;
            block.samplerate=rate;
            block.nch=channels;
            block.length=int(std::min<int64_t>(8192,total-off));
            block.samples=data.data();
            src->GetSamples(&block);
            if(block.samples_out<1 || block.samples_out>block.length) return {};
            for(int i=0;i<block.samples_out;++i,++off) {
                auto& bin=result->bins[off*1024/total];
                for(int c=0;c<channels;c++) {
                    float v=float(data[i*channels+c]);
                    bin.low=std::min(bin.low,v);
                    bin.high=std::max(bin.high,v);
                }
            }
        }
        return result;
    }
    void run() {
        std::unique_lock lock(mutex);
        while(!stop) {
            auto now=Time::now();
            if(priority.empty() && now<loadAfter){
                const auto until=loadAfter;
                ready.wait_until(lock,until);
                continue;
            }
            auto next=priority.empty()?std::find_if(wanted.begin(),wanted.end(),[&](auto& key){
                auto it=cache.find(key);
                return it==cache.end() || now-it->second.checked>std::chrono::seconds(5);
            }):wanted.begin();
            priority.clear();
            if(next==wanted.end()){ready.wait_for(lock,std::chrono::seconds(1));continue;}
            auto path=*next;
            auto previous=cache[path];
            bool interrupted=false;
            lock.unlock();
            std::optional<silence::FileStamp> stamp;
            std::shared_ptr<Waveform> data;
            try {
                stamp=silence::fileStamp(path);
                if(stamp) data=previous.stamp==stamp && previous.data ? previous.data : build(path,interrupted);
            } catch(...) {}
            lock.lock();
            if(interrupted || stop || !visible(path)) {
                if(!previous.data)cache.erase(path);
                continue;
            }
            if(data!=previous.data) {
                changed=true;
                if(data){data->revision=++clock; ++stats.completed;}
            }
            cache[path]={stamp,data,Time::now(),++clock};
            while(cache.size()>512) {
                auto victim=cache.end();
                for(auto i=cache.begin();i!=cache.end();++i)
                    if((victim==cache.end() || i->second.used<victim->second.used) && !visible(i->first)) victim=i;
                if(victim==cache.end()) break;
                cache.erase(victim);
            }
        }
    }
};
PeakCache::PeakCache()=default;
PeakCache::~PeakCache(){shutdown();}
bool PeakCache::init(void* (*fn)(const char*)) {
    impl_=std::make_unique<Impl>();
    auto& s=*impl_;
    s.open=reinterpret_cast<decltype(s.open)>(fn("PCM_Source_CreateFromFileEx"));
    s.destroy=reinterpret_cast<decltype(s.destroy)>(fn("PCM_Source_Destroy"));
    if(!s.open || !s.destroy) return false;
    s.worker=std::thread([&s]{s.run();});
    return true;
}
void PeakCache::setWanted(const std::vector<std::wstring>& paths,bool rowsChanged){
    auto& s=*impl_;
    std::lock_guard guard(s.mutex);
    if(rowsChanged && s.wanted==paths)return;
    if(rowsChanged){
        s.loadAfter=s.wanted.empty()?Impl::Time::time_point{}:
                    Impl::Time::now()+std::chrono::milliseconds(90);
    }else{
        // The preview always occupies the first slot, even if it was already
        // the first visible row when the user clicked it.
        s.priority=s.cache.count(preview_)?std::wstring{}:preview_;
    }
    s.wanted=paths;
    s.ready.notify_one();
}
const Waveform* PeakCache::find(const std::wstring& path)const {
    auto& s=*impl_;
    std::lock_guard guard(s.mutex);
    auto it=s.cache.find(path);
    if(it==s.cache.end() || !it->second.data) return nullptr;
    it->second.used=++s.clock;
    s.held.push_back(it->second.data);
    return it->second.data.get();
}
bool PeakCache::tick(){
    auto& s=*impl_;
    std::lock_guard guard(s.mutex);
    s.held.clear();
    bool changed=s.changed; s.changed=false; return changed;
}
PeakCacheStats PeakCache::stats() const {
    std::lock_guard guard(impl_->mutex);return impl_->stats;
}
void PeakCache::shutdown(){
    if(!impl_)return;
    {std::lock_guard guard(impl_->mutex);impl_->stop=true;impl_->ready.notify_one();}
    if(impl_->worker.joinable())impl_->worker.join();
    impl_.reset();
}
}
