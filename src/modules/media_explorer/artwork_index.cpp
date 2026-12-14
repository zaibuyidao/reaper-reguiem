#include "artwork_index.hpp"
#include "artwork_registry.hpp"
#include "artwork_store.hpp"
#include "files.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace covers {
namespace {
namespace fs=std::filesystem;
struct Indexer {
    fs::path root,config,directory;
    WithReader withReader;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> cancelled{},paused{};
    std::atomic<Key> current{};
    std::unordered_map<Key,Key> generations;
    Progress progress;
    // Keep only one copy of the in-progress, deduplicated FILE order.
    // The visible sidebar reads a bounded batch at a time.
    std::deque<CoverRef> preview;

    bool checkpoint(){
        if(paused){
            std::unique_lock lock(mutex);
            wake.wait(lock,[&]{return !paused || cancelled;});
        }
        return !cancelled;
    }
    bool readDatabases(Registry& registry){
        // REAPER may be rewriting the configuration as the menu closes.
        // Retry on this worker only, including the check before publishing.
        for(int attempt=0;attempt<3 && !cancelled;++attempt){
            if(attempt)std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if(registry.readForIndex(config,root))return true;
        }
        return false;
    }
    bool update(const fs::path& file,const Registry* registry,bool rebuild,const ReadCover& read){
        Key scope=databaseScope(file);
        current=scope;
        Store store(directory);
        store.open(scope);
        if(!store.available())return false;
        auto revision=[&]{return databaseRevision(fs::last_write_time(file),fs::file_size(file));};
        DatabaseStamp stamp{scope,revision()};
        if(!rebuild && store.indexed(stamp)){
            std::lock_guard lock(mutex);
            ++progress.skipped;
            return true;
        }
        auto catalog=readCatalog(file,[&]{return !checkpoint();});
        if(!catalog || catalog->scope!=scope || catalog->revision!=stamp.revision)return false;
        const int n=catalog->size();
        {
            std::lock_guard lock(mutex);
            progress.files=n;
        }
        // Never pause while holding a SQLite statement or a write transaction.
        store.prepare(*catalog,fileOrder,[&]{return cancelled.load();});

        std::vector<Key> order;
        order.reserve(n);
        std::unordered_set<Key> seen;
        int errors=0;
        for(int i=0;i<n;++i){
            if(paused || cancelled)store.flush();
            if(!checkpoint() || !store.available())return false;
            auto f=catalog->file(i);
            order.push_back(f.id);
            auto art=rebuild?std::optional<Key>{}:store.lookup(scope,f.id);
            Picture picture;
            if(!art){
                Key hash{};
                if(!f.id || f.path.empty() || !read(std::string(f.path),picture,hash)){
                    ++errors;
                    std::lock_guard lock(mutex);
                    ++progress.unreadable;
                }else{
                    art=hash;
                    store.put(scope,f.id,hash,seen.count(hash)?Picture{}:picture);
                }
            }
            if(art && *art && seen.insert(*art).second){
                std::lock_guard lock(mutex);
                preview.push_back({f.id,*art,std::string(f.path)});
            }
            if(!(i%32) || i+1==n){
                std::lock_guard lock(mutex);
                progress.processed=i+1;
            }
        }
        store.flush();
        if(!checkpoint() || revision()!=stamp.revision)return false;
        if(registry && !registry->unchanged()){
            Registry now;
            if(!readDatabases(now) ||
               std::find(now.databases.begin(),now.databases.end(),file)==now.databases.end())return false;
        }
        // Keep a previous complete gallery if a drive went offline mid-job.
        if(errors && store.indexed(stamp))return false;
        if(!errors)store.saveOrder(scope,fileOrder,order);
        std::deque<CoverRef> staged;
        {
            std::lock_guard lock(mutex);
            staged.swap(preview);
        }
        std::vector<CoverRef> tiles(std::make_move_iterator(staged.begin()),std::make_move_iterator(staged.end()));
        if(cancelled || !store.saveSnapshot({stamp,fileOrder,0,n},tiles,!errors))return false;
        std::lock_guard lock(mutex);
        ++generations[scope];
        return true;
    }
    std::string run(bool rebuild,const fs::path& single){
        silence::backgroundPriority();
        Registry registry;
        if(!withReader)return "Artwork indexing is unavailable.";
        std::vector<fs::path> files;
        if(!single.empty()){
            // Use the exact file resolved for the active shortcut, including
            // copied databases and databases with duplicate display names.
            files.push_back(single);
        }else{
            if(!readDatabases(registry))return "Cannot read saved Media Explorer shortcuts. Please retry.";
            std::unordered_set<Key> scopes;
            for(auto& path:registry.databases)
                if(scopes.insert(databaseScope(path)).second)files.push_back(path);
        }
        if(files.empty())return "No registered databases found.";
        withReader([&](const ReadCover& read){
            for(auto& file:files){
                if(!checkpoint())break;
                {
                    std::lock_guard lock(mutex);
                    progress.total=int(files.size());
                    ++progress.database;
                    progress.name=file.filename().u8string();
                    progress.processed=progress.files=0;
                }
                bool success=false;
                try{success=update(file,single.empty()?&registry:nullptr,rebuild,read);}catch(...){}
                std::deque<CoverRef> discarded;
                {
                    std::lock_guard lock(mutex);
                    current=0;
                    discarded.swap(preview);
                }
                if(!success && !cancelled){
                    std::lock_guard lock(mutex);
                    ++progress.failed;
                }
            }
        });
        return {};
    }
};
Indexer job;
}
void configureIndex(fs::path root,fs::path config,fs::path directory,WithReader reader){
    job.root=std::move(root);
    job.config=std::move(config);
    job.directory=std::move(directory);
    job.withReader=std::move(reader);
}
bool indexing(Key scope){return scope && job.current==scope;}
Key indexGeneration(Key scope){
    if(!scope)return 0;
    std::lock_guard lock(job.mutex);
    auto it=job.generations.find(scope);
    return it==job.generations.end()?0:it->second;
}
Progress indexProgress(){
    std::lock_guard lock(job.mutex);
    return job.progress;
}
std::vector<CoverRef> indexPreview(Key scope,size_t offset){
    std::lock_guard lock(job.mutex);
    if(!indexing(scope) || offset>=job.preview.size())return {};
    auto first=job.preview.begin()+offset;
    return {first,first+std::min<size_t>(128,job.preview.size()-offset)};
}
void startIndex(bool rebuild,fs::path single){
    if(indexProgress().active)return;
    if(job.worker.joinable())job.worker.join();
    std::lock_guard lock(job.mutex);
    job.progress={};
    job.progress.active=true;
    job.progress.rebuild=rebuild;
    job.cancelled=false;
    job.paused=false;
    try{
        job.worker=std::thread([rebuild,single]{
            std::string message;
            try{message=job.run(rebuild,single);}catch(...){message="Cannot finish artwork indexing.";}
            job.current=0;
            std::lock_guard lock(job.mutex);
            auto& p=job.progress;
            p.active=p.paused=false;
            p.message=!message.empty()?message:p.cancelled?"Cancelled":
                      p.failed || p.unreadable?"Finished with errors":"Completed";
        });
    }catch(...){
        job.progress.active=false;
        job.progress.message="Cannot start artwork indexing.";
    }
}
void pauseIndex(bool pause){
    std::lock_guard lock(job.mutex);
    if(!job.progress.active || job.cancelled)return;
    job.paused=job.progress.paused=pause;
    job.wake.notify_one();
}
void cancelIndex(){
    std::lock_guard lock(job.mutex);
    if(!job.progress.active)return;
    job.cancelled=job.progress.cancelled=true;
    job.paused=job.progress.paused=false;
    job.wake.notify_one();
}
void shutdownIndex(){
    cancelIndex();
    if(job.worker.joinable())job.worker.join();
}
}
