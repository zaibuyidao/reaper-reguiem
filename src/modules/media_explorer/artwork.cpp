#include "artwork.hpp"
#include "files.hpp"
#include <chrono>
#include <condition_variable>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace covers {
namespace {
using Clock=std::chrono::steady_clock;
using Stamp=std::optional<silence::FileStamp>;
PCM_source* (*openSource)(const char*,bool){};
void (*destroySource)(PCM_source*){};

uint64_t field(std::string_view info,std::string_view key) {
    auto p=info.find(key);
    if(p==info.npos)return 0;
    uint64_t n=0;
    auto end=info.data()+info.size();
    auto r=std::from_chars(info.data()+p+key.size(),end,n);
    return r.ec==std::errc{} && (r.ptr==end || *r.ptr==' ')?n:0;
}
struct Cache {
    struct Entry {
        Stamp stamp;
        Picture picture;
        Clock::time_point checked;
        uint64_t lastUse{};
    };
    std::unordered_map<std::wstring,Entry> entries;
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::wstring> wanted;
    std::wstring previewPath;
    bool stop{},dirty{};
    uint64_t serial{};
    std::vector<unsigned char> lastBytes;
    Picture lastPicture;
    std::thread worker;
    Cache():worker([this]{run();}){}
    ~Cache(){
        {std::lock_guard lock(mutex);stop=true;}
        wake.notify_one();worker.join();
    }
    Picture read(const std::wstring& path,uint64_t size) {
        auto name=silence::utf8(path);
        std::unique_ptr<PCM_source,decltype(destroySource)> source(openSource(name.c_str(),false),destroySource);
        if(!source)return {};
        // REAPER supplies the embedded picture's byte range, not a path.
        char info[2048]{};
        for(auto key:{"ID3:APIC","FLACPIC:APIC","MP4:covr"}) {
            if(source->Extended(PCM_SOURCE_EXT_GETMETADATA,const_cast<char*>(key),info,
                                reinterpret_cast<void*>(sizeof(info)-1))<=0)continue;
            auto offset=field(info,"offset:"),length=field(info,"length:");
            if(!offset || !length || length>32*1024*1024 || offset>=size || length>size-offset)continue;
            source.reset();
            std::ifstream file(std::filesystem::u8path(name),std::ios::binary);
            if(!file.seekg(std::streamoff(offset)))return {};
            std::vector<unsigned char> bytes(static_cast<size_t>(length));
            if(!file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(length)))return {};
            if(bytes==lastBytes)return lastPicture;
            lastPicture=decode(bytes);
            lastBytes=std::move(bytes);
            return lastPicture;
        }
        return {};
    }
    void run() {
        silence::backgroundPriority();
        std::unique_lock lock(mutex);
        while(!stop) {
            auto now=Clock::now();
            auto due=[&](const auto& path){
                auto it=entries.find(path);
                return it==entries.end() || now-it->second.checked>std::chrono::seconds(5);
            };
            std::wstring path;
            if(!previewPath.empty() && due(previewPath))path=previewPath;
            else {
                auto next=std::find_if(wanted.begin(),wanted.end(),due);
                if(next==wanted.end()){wake.wait_for(lock,std::chrono::seconds(1));continue;}
                path=*next;
            }
            auto prior=entries[path];
            lock.unlock();
            Stamp stamp;
            Picture picture;
            try {
                stamp=silence::fileStamp(path);
                if(stamp)picture=stamp==prior.stamp?prior.picture:read(path,stamp->size);
            } catch(...) {stamp.reset();}
            lock.lock();
            if(stop)break;
            dirty|=prior.picture!=picture;
            entries[path]={stamp,picture,Clock::now(),++serial};
            // 1024 full 128x128 thumbnails occupy at most 64 MiB. Retain
            // negative lookups too and never evict a currently visible row.
            if(entries.size()>1024){
                auto victim=entries.end();
                for(auto it=entries.begin();it!=entries.end();++it)
                    if(it->first!=previewPath && (victim==entries.end() || it->second.lastUse<victim->second.lastUse) &&
                       std::find(wanted.begin(),wanted.end(),it->first)==wanted.end())victim=it;
                if(victim!=entries.end())entries.erase(victim);
            }
        }
    }
};
std::unique_ptr<Cache> cache;
bool ready(bool needed){
    if(!cache && needed && openSource && destroySource)cache=std::make_unique<Cache>();
    return bool(cache);
}
}
void init(void* (*get)(const char*)) {
    openSource=reinterpret_cast<decltype(openSource)>(get("PCM_Source_CreateFromFileEx"));
    destroySource=reinterpret_cast<decltype(destroySource)>(get("PCM_Source_Destroy"));
}
void visible(const std::vector<std::wstring>& paths) {
    if(!ready(!paths.empty()))return;
    std::lock_guard lock(cache->mutex);
    if(cache->wanted==paths)return;
    cache->wanted=paths;
    cache->wake.notify_one();
}
void preview(const std::wstring& path) {
    if(!ready(!path.empty()))return;
    std::lock_guard lock(cache->mutex);
    if(cache->previewPath==path)return;
    cache->previewPath=path;
    cache->wake.notify_one();
}
Picture find(const std::wstring& path) {
    if(!cache || path.empty())return {};
    std::lock_guard lock(cache->mutex);
    auto it=cache->entries.find(path);
    if(it==cache->entries.end())return {};
    it->second.lastUse=++cache->serial;
    return it->second.picture;
}
bool changed() {
    if(!cache)return false;
    std::lock_guard lock(cache->mutex);
    bool result=cache->dirty;cache->dirty=false;return result;
}
void shutdown(){cache.reset();}
}
