#include "artwork.hpp"
#include "files.hpp"
#include "artwork_store.hpp"
#include "artwork_index.hpp"
#include "preview_io.hpp"
#include <chrono>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace covers {
namespace {
using Clock=std::chrono::steady_clock;
constexpr size_t resultLimit=4096;
using Stamp=std::optional<silence::FileStamp>;
std::filesystem::path directory,resource,config;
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
// REAPER can report FLACPIC offsets relative to the PICTURE block,
// whereas ID3 and MP4 describe positions in the whole media file.
uint64_t flacOffset(std::ifstream& file,uint64_t size,uint64_t offset,uint64_t length){
    unsigned char header[4]{};
    if(!file.read(reinterpret_cast<char*>(header),4) || std::memcmp(header,"fLaC",4))return offset;
    uint64_t pos=4;
    for(int i=0;i<1024 && pos+4<=size;++i){
        if(!file.seekg(std::streamoff(pos)) || !file.read(reinterpret_cast<char*>(header),4))break;
        pos+=4;
        uint64_t bytes=(unsigned(header[1])<<16)|(unsigned(header[2])<<8)|header[3];
        if(bytes>size-pos)break;
        if((header[0]&127)==6 && offset<=bytes && bytes-offset==length)return pos+offset;
        if(header[0]&128)break;
        pos+=bytes;
    }
    return offset;
}
struct Reader {
    std::vector<unsigned char> lastBytes;
    Picture lastPicture;
    std::weak_ptr<const Image> previous;
    Key lastHash{};
    // Hash the decoded pixels so tag offsets, filenames and image metadata
    // do not affect deduplication. Only the worker reads this state.
    uint64_t identify(const Picture& picture){
        if(previous.lock()!=picture){
            previous=picture;
            lastHash=fingerprint(*picture);
        }
        return lastHash;
    }
    Picture read(const std::wstring& path,uint64_t size,bool& verified) {
        auto name=silence::utf8(path);
        std::unique_ptr<PCM_source,decltype(destroySource)> source(openSource(name.c_str(),false),destroySource);
        if(!source)return {};
        // REAPER supplies the embedded picture's byte range, not a path.
        bool hasData=false;
        char info[2048]{};
        for(auto key:{"ID3:APIC","FLACPIC:APIC","MP4:covr"}) {
            if(source->Extended(PCM_SOURCE_EXT_GETMETADATA,const_cast<char*>(key),info,
                                reinterpret_cast<void*>(sizeof(info)-1))<=0)continue;
            hasData=true;
            auto offset=field(info,"offset:"),length=field(info,"length:");
            if(!offset || !length || length>32*1024*1024 || offset>=size || length>size-offset)continue;
            source.reset();
            std::ifstream file(std::filesystem::u8path(name),std::ios::binary);
            if(key[0]=='F')offset=flacOffset(file,size,offset,length);
            if(!file.seekg(std::streamoff(offset)))return {};
            std::vector<unsigned char> bytes(static_cast<size_t>(length));
            if(!file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(length)))return {};
            if(bytes==lastBytes && lastPicture){verified=true;return lastPicture;}
            lastPicture=decode(bytes);
            verified=bool(lastPicture);
            lastBytes=std::move(bytes);
            return lastPicture;
        }
        verified=!hasData;
        return {};
    }
};
struct Cache {
    struct Entry {
        Stamp stamp;
        Picture picture;
        Clock::time_point checked;
        uint64_t lastUse{};
        Key art{};
    };
    std::unordered_map<std::wstring,Entry> entries;
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::wstring> wanted;
    std::vector<Track> viewport,found;
    std::deque<Track> scan;
    std::shared_ptr<const Catalog> catalog;
    std::unique_ptr<Order> prepared,resume;
    bool start{},complete{},lastBatch{};
    View requested;
    std::unique_ptr<RestoredGallery> restored;
    bool restoring{},finished{};
    int processed{};
    Key generation{};
    std::wstring previewPath,metadataPath;
    bool stop{},dirty{},galleryActive{};
    uint64_t serial{};
    Reader reader;
    std::thread worker;
    Cache():worker([this]{run();}){}
    ~Cache(){
        {std::lock_guard lock(mutex);stop=true;}
        wake.notify_one();worker.join();
    }
    void run() {
        silence::backgroundPriority();
        Store store(directory);
        std::shared_ptr<const Catalog> source;
        Key scope{},sort{},session{},indexRevision{};
        std::vector<Key> order;
        View view;
        std::vector<CoverRef> snapshot;
        bool verifiedAll=true;
        std::unordered_set<Key> seen;
        bool full=false,writing=false,valid=true;
        std::unique_ptr<Order> replay;
        size_t inserted=0;
        int cursor=0;
        bool idle=false;
        Clock::time_point nextReview{};
        std::unique_lock lock(mutex);
        while(!stop){
            if(session!=generation){
                session=generation;
                idle=false;
                lock.unlock();
                store.release();
                source.reset();replay.reset();
                seen.clear();order.clear();snapshot.clear();verifiedAll=true;
                scope=sort=0;cursor=0;inserted=0;
                full=writing=false;valid=true;
                lock.lock();
                continue;
            }
            auto now=Clock::now();
            auto due=[&](const std::wstring& path){
                auto it=entries.find(path);
                return it==entries.end() || now-it->second.checked>std::chrono::seconds(5);
            };
            Track task;
            bool scanning=false,tile=false;
            if(!previewPath.empty() && due(previewPath))task.path=previewPath;
            else if(!metadataPath.empty() && due(metadataPath))task.path=metadataPath;
            else if(galleryActive && restoring){
                view=requested;
                scope=view.database.scope;
                restoring=false;
                lock.unlock();
                store.open(scope);
                auto result=std::make_unique<RestoredGallery>();
                // Filtered views need the same permission check but must
                // never restore covers from outside the search results.
                auto saved=view.sample?store.snapshot(view):std::optional<Snapshot>{};
                result->needsConsent=!saved && !store.hasGallery(scope);
                result->updating=!saved && !result->needsConsent && !store.indexed(view.database);
                if(saved){
                    result->exact=saved->exact;
                    result->paths.reserve(saved->tiles.size());
                    for(auto& ref:saved->tiles)
                        result->paths.push_back({audition::decode(ref.path.c_str()),ref.id,ref.art});
                }
                lock.lock();
                if(session==generation){
                    restored=std::move(result);
                    idle=restored->exact;
                    nextReview=Clock::now()+std::chrono::seconds(1);
                }
                continue;
            }else if(auto it=std::find_if(wanted.begin(),wanted.end(),due);it!=wanted.end())task.path=*it;
            else if(galleryActive){
                auto visible=std::find_if(viewport.begin(),viewport.end(),[&](const Track& t){
                    auto entry=entries.find(t.path);
                    return entry==entries.end() || (entry->second.picture
                        ? entry->second.art!=t.art : due(t.path));
                });
                if(visible!=viewport.end()){task=*visible;tile=true;}
                else if(start && !indexing(requested.database.scope)){
                    source=std::move(catalog);
                    scope=source?source->scope:0;
                    view=requested;sort=view.sort;full=complete;
                    indexRevision=indexGeneration(scope);
                    start=false;
                    lock.unlock();
                    store.open(scope);
                    auto plan=std::make_unique<Order>();
                    if(full && source){
                        order.reserve(source->size());
                        *plan=store.prepare(*source,sort,[&]{
                            std::lock_guard guard(mutex);
                            return stop || generation!=session || !galleryActive;
                        });
                    }
                    lock.lock();
                    if(session==generation){
                        // A divider drag can interrupt an initial reconciliation.
                        // Retry it when visible, never fall back to a full row walk.
                        if(!galleryActive && full){catalog=std::move(source);start=true;}
                        else prepared=std::move(plan);
                    }
                    continue;
                }
                else if(!start && found.size()<resultLimit && !indexing(scope)){
                    if(resume)replay=std::move(resume);
                    if(replay && cursor<source->size()){
                        // Rebuild compact tiles in bounded runs off the UI mutex.
                        // Only cache misses need a path and a media read here.
                        lock.unlock();
                        std::vector<Track> hits;
                        for(int n=0;n<512 && cursor<source->size();++n){
                            auto slot=replay->at(cursor++,inserted);
                            order.push_back(slot.id);
                            auto known=store.lookup(scope,slot.id);
                            if(known){
                                if(*known && seen.insert(*known).second){
                                    hits.push_back({{},slot.id,*known,slot.index});
                                    snapshot.push_back({slot.id,*known,std::string(source->file(slot.index).path)});
                                }
                                continue;
                            }
                            task.id=slot.id;
                            auto path=source->file(slot.index).path;
                            task.path=audition::decode(std::string(path).c_str());
                            break;
                        }
                        lock.lock();
                        if(session!=generation || stop)continue;
                        processed=cursor;
                        for(auto& hit:hits)found.push_back(std::move(hit));
                        if(task.path.empty())continue;
                        scanning=true;
                    }else if(!scan.empty()){
                        task=std::move(scan.front());scan.pop_front();
                        if(full){
                            valid=valid && task.id;
                            order.push_back(task.id);
                        }
                        scanning=true;
                    }else if(replay || lastBatch){
                        lastBatch=false;
                        lock.unlock();
                        if(full && source && valid && order.size()==size_t(source->size()) &&
                           indexRevision==indexGeneration(scope) && !indexing(scope)){
                            if(!replay || replay->provisional || !replay->added.empty() || replay->removed)
                                store.saveOrder(scope,sort,order);
                            if(view.sample)store.saveSnapshot(view,snapshot,verifiedAll);
                        }
                        snapshot.clear();
                        store.release();
                        replay.reset();order.clear();seen.clear();
                        writing=false;
                        idle=true;
                        nextReview=Clock::now()+std::chrono::seconds(1);
                        lock.lock();
                        if(session==generation)finished=true;
                        continue;
                    }
                }
            }
            if(task.path.empty()){
                if(writing){
                    lock.unlock();store.flush();lock.lock();
                    writing=false;
                    continue;
                }
                // No cache maintenance during scanning, dragging or while hidden.
                // Return to preview/viewport work between every small transaction.
                if(galleryActive && idle && now>=nextReview){
                    lock.unlock();
                    auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
                    bool more=store.maintain(config,resource,scope,seconds);
                    nextReview=Clock::now()+(more?std::chrono::milliseconds(10):std::chrono::minutes(5));
                    lock.lock();
                    continue;
                }
                if(galleryActive && idle && nextReview<=now+std::chrono::seconds(1))
                    wake.wait_until(lock,nextReview);
                else if(previewPath.empty() && metadataPath.empty() && wanted.empty() && !galleryActive)wake.wait(lock);
                else wake.wait_for(lock,std::chrono::seconds(1));
                continue;
            }
            auto& path=task.path;
            auto entry=entries.find(path);
            auto prior=entry==entries.end()?Entry{}:entry->second;
            lock.unlock();
            Stamp stamp;
            Picture picture;
            Key hash{};
            bool hit=false,verified=false;
            try{
                if(scanning && task.id){
                    if(auto value=store.lookup(scope,task.id)){hash=*value;hit=true;}
                }
                if(tile && task.art)picture=store.load(task.art);
                if(!hit && !picture){
                    stamp=silence::fileStamp(path);
                    if(scanning && !scope && stamp){
                        task.id=digest(silence::utf8(path),stamp->modified ^ (stamp->size*1099511628211ULL));
                        if(auto value=store.lookup(0,task.id)){hash=*value;hit=true;}
                    }
                    if(stamp && !hit){
                        if(stamp==prior.stamp && prior.picture && !(scanning && scope)){
                            picture=prior.picture;
                            verified=true;
                        }else picture=reader.read(path,stamp->size,verified);
                        if((scanning || tile) && verified){
                            hash=picture?reader.identify(picture):0;
                            if(scanning || hash==task.art){
                                bool first=picture && (tile || !seen.count(hash));
                                store.put(scope,tile?0:task.id,hash,first?picture:Picture{});
                                writing=true;
                            }
                        }
                    }
                }
            }catch(...){stamp.reset();}
            if(scanning && hash && !seen.insert(hash).second)hash=0;
            if(scanning && full){
                if(!hit && !verified)verifiedAll=false;
                if(hash)snapshot.push_back({task.id,hash,silence::utf8(path)});
            }
            lock.lock();
            if(stop)break;
            if((scanning || tile) && session!=generation)continue;
            if(scanning){
                if(!replay)++processed;
                if(!hash)continue;
                task.art=hash;
                found.push_back(task);
                if(hit)continue;
            }
            bool foreground=path==previewPath || std::find(wanted.begin(),wanted.end(),path)!=wanted.end();
            if(foreground && prior.picture!=picture)dirty=true;
            auto art=tile?task.art:(scanning?hash:0);
            entries[path]={stamp,picture,Clock::now(),++serial,art};
            // 640 full 160x160 thumbnails occupy at most 63 MiB. Retain
            // negative lookups too and never evict a currently visible row.
            if(entries.size()>640){
                auto victim=entries.end();
                for(auto it=entries.begin();it!=entries.end();++it)
                    if(it->first!=previewPath && it->first!=metadataPath && (victim==entries.end() || it->second.lastUse<victim->second.lastUse) &&
                       std::find(wanted.begin(),wanted.end(),it->first)==wanted.end() &&
                       std::none_of(viewport.begin(),viewport.end(),[&](const Track& t){return t.path==it->first;}))victim=it;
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
    auto getPath=reinterpret_cast<const char*(*)()>(get("GetResourcePath"));
    auto root=getPath?getPath():nullptr;
    if(root && *root){
        resource=std::filesystem::u8path(root);
        directory=resource/"Requiem"/"Data"/"Artwork";
        auto getIni=reinterpret_cast<const char*(*)()>(get("get_ini_file"));
        auto ini=getIni?getIni():nullptr;
        config=ini && *ini?std::filesystem::u8path(ini):resource/"reaper.ini";
    }
    openSource=reinterpret_cast<decltype(openSource)>(get("PCM_Source_CreateFromFileEx"));
    destroySource=reinterpret_cast<decltype(destroySource)>(get("PCM_Source_Destroy"));
    if(openSource && destroySource && !directory.empty()){
        configureIndex(resource,config,directory,[](const auto& visit){
            Reader reader;
            visit([&](const std::string& name,Picture& image,Key& hash){
                auto path=audition::decode(name.c_str());
                auto stamp=silence::fileStamp(path);
                if(!stamp)return false;
                bool verified=false;
                image=reader.read(path,stamp->size,verified);
                hash=image?reader.identify(image):0;
                return verified;
            });
        });
    }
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
void metadata(const std::wstring& path){
    if(!ready(!path.empty()))return;
    std::lock_guard lock(cache->mutex);
    if(cache->metadataPath==path)return;
    cache->metadataPath=path;
    cache->wake.notify_one();
}
void setGalleryActive(bool active){
    if(!ready(active))return;
    std::lock_guard lock(cache->mutex);
    cache->galleryActive=active;
    if(active)cache->wake.notify_one();
}
void resetGallery(){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    ++cache->generation;
    cache->scan.clear();
    cache->start=cache->lastBatch=cache->restoring=cache->finished=false;
    cache->restored.reset();
    cache->processed=0;
    cache->catalog.reset();
    cache->prepared.reset();
    cache->resume.reset();
    cache->wake.notify_one();
    cache->found.clear();
    cache->viewport.clear();
}
void restoreGallery(View view){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    cache->requested=view;
    cache->restoring=true;
    cache->wake.notify_one();
}
std::unique_ptr<RestoredGallery> takeRestoredGallery(){
    if(!cache)return {};
    std::lock_guard lock(cache->mutex);
    return std::move(cache->restored);
}
void beginGallery(std::shared_ptr<const Catalog> catalog,bool full,View view){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    cache->catalog=std::move(catalog);
    cache->complete=full;
    cache->requested=view;
    cache->start=true;
    cache->wake.notify_one();
}
std::unique_ptr<Order> takeOrder(){
    if(!cache)return {};
    std::lock_guard lock(cache->mutex);
    return std::move(cache->prepared);
}
void replayOrder(std::unique_ptr<Order> order){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    cache->resume=std::move(order);
    cache->wake.notify_one();
}
bool galleryHasRoom(){
    if(!cache)return false;
    std::lock_guard lock(cache->mutex);
    return cache->galleryActive && cache->scan.size()<512;
}
void scanGallery(std::vector<Track> paths,bool last){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    cache->lastBatch=last;
    for(auto& path:paths)cache->scan.push_back(std::move(path));
    cache->wake.notify_one();
}
std::vector<Track> takeGallery(bool& finished,int& processed){
    std::vector<Track> result;
    if(cache){
        std::lock_guard lock(cache->mutex);
        finished=cache->finished;
        processed=cache->processed;
        result.swap(cache->found);
        if(result.size()>=resultLimit)cache->wake.notify_one();
    }
    return result;
}
void galleryViewport(const std::vector<Track>& paths){
    if(!cache)return;
    std::lock_guard lock(cache->mutex);
    if(cache->viewport==paths)return;
    cache->viewport=paths;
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
void shutdown(){shutdownIndex();cache.reset();}
}
