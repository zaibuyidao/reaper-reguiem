#include "artwork_store.hpp"
#include "artwork_registry.hpp"
#include <chrono>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace covers {
namespace {
// Resolve the stable SQLite C interface at runtime, like the Linux image
// decoder. A missing system SQLite must not prevent REAPER loading Requiem.
struct sqlite3;
struct sqlite3_stmt;
using I64=long long;
constexpr int ok=0,row=100,done=101,normalTimeoutMs=80;
struct Api {
#ifdef _WIN32
    HMODULE lib=LoadLibraryExW(L"winsqlite3.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    ~Api(){if(lib)FreeLibrary(lib);}
#else
#ifdef __APPLE__
    void* lib=dlopen("/usr/lib/libsqlite3.dylib",RTLD_LOCAL|RTLD_LAZY);
#else
    void* lib=dlopen("libsqlite3.so.0",RTLD_LOCAL|RTLD_LAZY);
#endif
    ~Api(){if(lib)dlclose(lib);}
#endif
    bool ready=lib!=nullptr;
    template<class T>T get(const char* name){
        if(!lib)return nullptr;
#ifdef _WIN32
        auto symbol=GetProcAddress(lib,name);
#else
        auto symbol=dlsym(lib,name);
#endif
        if(!symbol)ready=false;
        T value{};
        static_assert(sizeof(value)==sizeof(symbol));
        std::memcpy(&value,&symbol,sizeof(value));
        return value;
    }
    int (*open)(const char*,sqlite3**)=get<decltype(open)>("sqlite3_open");
    int (*close)(sqlite3*)=get<decltype(close)>("sqlite3_close");
    int (*timeout)(sqlite3*,int)=get<decltype(timeout)>("sqlite3_busy_timeout");
    int (*exec)(sqlite3*,const char*,int(*)(void*,int,char**,char**),void*,char**)=get<decltype(exec)>("sqlite3_exec");
    int (*prepare)(sqlite3*,const char*,int,sqlite3_stmt**,const char**)=get<decltype(prepare)>("sqlite3_prepare_v2");
    int (*finish)(sqlite3_stmt*)=get<decltype(finish)>("sqlite3_finalize");
    int (*reset)(sqlite3_stmt*)=get<decltype(reset)>("sqlite3_reset");
    int (*step)(sqlite3_stmt*)=get<decltype(step)>("sqlite3_step");
    int (*bind)(sqlite3_stmt*,int,I64)=get<decltype(bind)>("sqlite3_bind_int64");
    int (*data)(sqlite3_stmt*,int,const void*,int,void(*)(void*))=get<decltype(data)>("sqlite3_bind_blob");
    I64 (*number)(sqlite3_stmt*,int)=get<decltype(number)>("sqlite3_column_int64");
    const void* (*blob)(sqlite3_stmt*,int)=get<decltype(blob)>("sqlite3_column_blob");
    int (*bytes)(sqlite3_stmt*,int)=get<decltype(bytes)>("sqlite3_column_bytes");
};
struct Error {};
void check(int result){if(result!=ok)throw Error{};}
struct Statement {
    Api& api;
    sqlite3_stmt* stmt{};
    Statement(Api& a,sqlite3* db,const char* sql):api(a){check(api.prepare(db,sql,-1,&stmt,nullptr));}
    Statement(const Statement&)=delete;
    ~Statement(){if(stmt)api.finish(stmt);}
    void bind(int i,Key k){check(api.bind(stmt,i,static_cast<I64>(k)));}
    void data(int i,const void* p,int n){check(api.data(stmt,i,p,n,nullptr));}
    Key number(int i){return static_cast<Key>(api.number(stmt,i));}
    const void* blob(int i){return api.blob(stmt,i);}
    int size(int i){return api.bytes(stmt,i);}
    bool next(){
        auto rc=api.step(stmt);
        if(rc==row)return true;
        if(rc!=done)throw Error{};
        return false;
    }
    void write(){if(next())throw Error{};check(api.reset(stmt));}
};
using Clock=std::chrono::steady_clock;
}

Key fingerprint(const Image& image){
    Key id=(Key(image.w)<<32)|image.h;
    for(auto pixel:image.pixels)id=(id^pixel)*1099511628211ULL;
    return id?id:1;
}
struct Store::Impl {
    std::filesystem::path path;
    std::unique_ptr<Api> api;
    sqlite3* db{};
    bool failed{},bulk{};
    Key scope{};
    std::unordered_map<Key,Key> known;
    struct Change { Key scope,id,art; Picture image; };
    std::vector<Change> writes;
    Clock::time_point deadline{};
    int thumbnails{};
    explicit Impl(std::filesystem::path dir):path(std::move(dir)){}
    ~Impl(){if(db)api->close(db);}
    void exec(const char* sql){check(api->exec(db,sql,nullptr,nullptr,nullptr));}
    void fail(){
        if(db)api->exec(db,"ROLLBACK",nullptr,nullptr,nullptr);
        failed=true;
        writes.clear();
    }
    void start(){
        if(path.empty() || failed || db)return;
        api=std::make_unique<Api>();
        if(!api->ready){failed=true;return;}
        std::error_code ec;
        std::filesystem::create_directories(path,ec);
        if(ec)throw Error{};
        auto file=(path/"artwork-v1.sqlite3").u8string();
        check(api->open(file.c_str(),&db));
        check(api->timeout(db,normalTimeoutMs));
        exec("PRAGMA trusted_schema=OFF; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;"
             "PRAGMA cache_size=-8192; PRAGMA wal_autocheckpoint=512;"
             "CREATE TABLE IF NOT EXISTS files(scope INTEGER,id INTEGER,art INTEGER NOT NULL,"
             "PRIMARY KEY(scope,id)) WITHOUT ROWID;"
             "CREATE TABLE IF NOT EXISTS thumbs(seq INTEGER PRIMARY KEY,art INTEGER UNIQUE,"
             "w INTEGER,h INTEGER,pixels BLOB);"
             "CREATE TABLE IF NOT EXISTS layouts(scope INTEGER PRIMARY KEY,sort INTEGER,ids BLOB);"
             "CREATE TABLE IF NOT EXISTS galleries(scope INTEGER,sort INTEGER,revision INTEGER,"
             "sample INTEGER,total INTEGER,complete INTEGER,tiles BLOB,PRIMARY KEY(scope,sort)) WITHOUT ROWID;"
             "CREATE TABLE IF NOT EXISTS cleanup(scope INTEGER PRIMARY KEY,missing_since INTEGER NOT NULL);");
    }
    // Scope zero belongs to ordinary folders and is never retired. Its row
    // in cleanup is only a durable request to collect orphan thumbnails.
    struct Cleanup {
        Registry registry;
        std::vector<Key> expired;
        std::unordered_set<Key> candidates;
        Key active{},version{},scope{},id{};
        bool sweeping{},scanned{};
    };
    std::unique_ptr<Cleanup> cleanup;
    static constexpr std::int64_t retention=7*24*60*60;
    void forget(Key key){
        Statement clear(*api,db,"DELETE FROM cleanup WHERE scope=?");
        clear.bind(1,key);clear.write();
    }
    void protect(Key active){
        cleanup.reset();
        if(!active)return;
        Statement check(*api,db,"SELECT 1 FROM cleanup WHERE scope=?");
        check.bind(1,active);
        if(check.next()){check.next();forget(active);}
    }
    // Seek to each next primary-key prefix, including legacy caches with
    // no saved layout. DISTINCT or GROUP BY would walk every audio record.
    void review(Cleanup& job,std::int64_t now){
        std::unordered_set<Key> absent;
        auto consider=[&](Key key){
            if(key && key!=job.active && !job.registry.live.count(key))absent.insert(key);
        };
        Statement first(*api,db,"SELECT scope FROM files ORDER BY scope LIMIT 1");
        if(first.next()){
            auto key=first.number(0);
            first.next();
            for(;;){
                consider(key);
                Statement next(*api,db,"SELECT scope FROM files WHERE scope>? ORDER BY scope LIMIT 1");
                next.bind(1,key);
                if(!next.next())break;
                key=next.number(0);
            }
        }
        Statement layouts(*api,db,"SELECT scope FROM layouts UNION SELECT scope FROM galleries");
        while(layouts.next())consider(layouts.number(0));
        std::vector<Key> recovered;
        Statement pending(*api,db,"SELECT scope,missing_since FROM cleanup WHERE scope<>0");
        while(pending.next()){
            auto key=pending.number(0),since=pending.number(1);
            if(!absent.erase(key))recovered.push_back(key);
            else if(since>0 && since<=Key(now-retention))job.expired.push_back(key);
        }
        for(auto key:recovered)forget(key);
        if(!absent.empty()){
            Statement mark(*api,db,"INSERT INTO cleanup VALUES(?,?)");
            for(auto key:absent){mark.bind(1,key);mark.bind(2,now);mark.write();}
        }
    }
    void retire(Cleanup& job,std::int64_t now){
        auto key=job.expired.back();
        // A second REAPER instance can restore this database between slices.
        Statement pending(*api,db,"SELECT 1 FROM cleanup WHERE scope=? AND missing_since BETWEEN 1 AND ?");
        pending.bind(1,key);pending.bind(2,now-retention);
        if(!pending.next()){job.expired.pop_back();return;}
        pending.next();
        Statement del(*api,db,"DELETE FROM files WHERE scope=? AND id IN "
            "(SELECT id FROM files WHERE scope=? ORDER BY id LIMIT 512)");
        del.bind(1,key);del.bind(2,key);del.write();
        exec("INSERT OR IGNORE INTO cleanup VALUES(0,0)");
        Statement left(*api,db,"SELECT 1 FROM files WHERE scope=? LIMIT 1");
        left.bind(1,key);
        if(left.next())return;
        Statement layout(*api,db,"DELETE FROM layouts WHERE scope=?");
        layout.bind(1,key);layout.write();
        Statement gallery(*api,db,"DELETE FROM galleries WHERE scope=?");
        gallery.bind(1,key);gallery.write();
        forget(key);
        job.expired.pop_back();
    }
    Key dataVersion(){
        Statement version(*api,db,"PRAGMA data_version");
        if(!version.next())throw Error{};
        return version.number(0);
    }
    // No new full-size SQL index or per-thumbnail file scans. Keep only
    // thumbnail keys in memory, subtract references across ALL scopes in
    // short read slices and never hold a cursor open between slices.
    bool sweep(Cleanup& job){
        if(!job.sweeping){
            Statement needed(*api,db,"SELECT 1 FROM cleanup WHERE scope=0");
            if(!needed.next())return false;
            job.version=dataVersion();
            Statement images(*api,db,"SELECT art FROM thumbs");
            while(images.next())job.candidates.insert(images.number(0));
            job.sweeping=true;
        }
        if(!job.scanned && !job.candidates.empty()){
            Statement rows(*api,db,job.id?
                "SELECT scope,id,art FROM files WHERE (scope,id)>(?,?) ORDER BY scope,id LIMIT 4096":
                "SELECT scope,id,art FROM files ORDER BY scope,id LIMIT 4096");
            if(job.id){rows.bind(1,job.scope);rows.bind(2,job.id);}
            int count=0;
            while(rows.next()){
                job.scope=rows.number(0);
                job.id=rows.number(1);
                job.candidates.erase(rows.number(2));
                ++count;
            }
            if(count==4096 && !job.candidates.empty())return true;
            job.scanned=true;
        }
        // BEGIN IMMEDIATE excludes concurrent writers between the version
        // test and deletion. Local writes invalidate the job in put/release.
        exec("BEGIN IMMEDIATE");
        if(dataVersion()!=job.version){
            exec("ROLLBACK");
            return false; // Retry the durable request with a fresh snapshot.
        }
        Statement del(*api,db,"DELETE FROM thumbs WHERE art=?");
        for(int i=0;i<8 && !job.candidates.empty();++i){
            auto it=job.candidates.begin();
            del.bind(1,*it);del.write();
            job.candidates.erase(it);
        }
        if(job.candidates.empty())forget(0);
        exec("COMMIT");
        return !job.candidates.empty();
    }
    bool maintain(const std::filesystem::path& config,const std::filesystem::path& root,
                  Key active,std::int64_t now){
        if(now<=retention || !writes.empty() || bulk)return false;
        if(!cleanup){
            cleanup=std::make_unique<Cleanup>();
            cleanup->active=active;
            if(!cleanup->registry.read(config,root))return false;
            exec("BEGIN");
            review(*cleanup,now);
            exec("COMMIT");
        }
        auto& job=*cleanup;
        if(job.active!=active || !job.registry.unchanged()){
            cleanup.reset();
            return true; // Reconcile restored shortcuts before continuing.
        }
        if(job.expired.empty())return sweep(job);
        exec("BEGIN IMMEDIATE");
        retire(job,now);
        if(!job.registry.unchanged()){
            exec("ROLLBACK");
            cleanup.reset();
            return true;
        }
        exec("COMMIT");
        return true;
    }
    void writeBatch(){
        Statement file(*api,db,"INSERT OR REPLACE INTO files VALUES(?,?,?)");
        Statement thumb(*api,db,"INSERT OR IGNORE INTO thumbs(art,w,h,pixels) VALUES(?,?,?,?)");
        for(auto& v:writes){
            if(v.image){
                auto& image=*v.image;
                thumb.bind(1,v.art);thumb.bind(2,image.w);thumb.bind(3,image.h);
                thumb.data(4,image.pixels.data(),int(image.pixels.size()*4));
                thumb.write();
                ++thumbnails;
            }
            if(v.id){
                file.bind(1,v.scope);file.bind(2,v.id);file.bind(3,v.art);file.write();
            }
        }
    }
    void commit(){
        if(writes.empty())return;
        exec("BEGIN IMMEDIATE");
        writeBatch(); // Finalize static blob bindings before releasing the images.
        // Cap the thumbnail payload at about 512 MiB. SQLite reuses freed
        // pages. Eviction never removes fingerprints or the file index.
        if(thumbnails>=64){
            exec("DELETE FROM thumbs WHERE seq <= (SELECT seq FROM thumbs ORDER BY seq DESC LIMIT 1 OFFSET 5120)");
            thumbnails=0;
        }
        exec("COMMIT");
        writes.clear();
    }
};
Store::Store(std::filesystem::path dir):impl(std::make_unique<Impl>(std::move(dir))){}
Store::~Store(){flush();}
void Store::open(Key active){
    try{impl->start();}catch(...){impl->fail();}
    if(available() && active){
        try{impl->protect(active);}catch(...){impl->cleanup.reset();}
    }
}
bool Store::maintain(const std::filesystem::path& config,const std::filesystem::path& root,
                     Key active,std::int64_t now){
    if(!available())return false;
    // Never wait behind another writer for optional maintenance.
    impl->api->timeout(impl->db,0);
    bool more=false;
    try{
        more=impl->maintain(config,root,active,now);
    }catch(...){
        // A locked/changed cache or unreadable registry must not disable browsing.
        impl->api->exec(impl->db,"ROLLBACK",nullptr,nullptr,nullptr);
    }
    impl->api->timeout(impl->db,normalTimeoutMs);
    if(!more)impl->cleanup.reset();
    return more;
}
bool Store::available() const {return impl->db && !impl->failed;}
void Store::flush(){try{impl->commit();}catch(...){impl->fail();}}
void Store::release(){
    impl->cleanup.reset();
    flush();
    impl->bulk=false;
    decltype(impl->known){}.swap(impl->known);
}
Order Store::prepare(const Catalog& catalog,Key sort,const std::function<bool()>& cancelled){
    release();
    open();
    if(!available() || !catalog.size())return {};
    auto& s=*impl;
    try{
        s.scope=catalog.scope;
        // A manual scan only knows FILE order. It can seed the first
        // native view, but must pass the same UI probes as a saved layout.
        Statement order(*s.api,s.db,"SELECT ids,sort FROM layouts WHERE scope=? AND sort IN (?,?)");
        order.bind(1,s.scope);order.bind(2,sort);order.bind(3,fileOrder);
        std::vector<Key> old;
        bool provisional=false;
        if(sort!=fileOrder && order.next()){
            provisional=order.number(1)==fileOrder;
            auto n=order.size(0);
            if(n>0 && n<=16000000 && n%sizeof(Key)==0 && order.blob(0)){
                old.resize(n/sizeof(Key));
                std::memcpy(old.data(),order.blob(0),n);
            }
            order.next();
        }
        Statement records(*s.api,s.db,"SELECT id,art FROM files WHERE scope=?");
        records.bind(1,s.scope);
        if(!records.next()){
            s.bulk=true; // A new scope has no cached files to query individually.
            return {};
        }
        // Only a complete immutable REAPER index is authoritative for
        // deletions. Never compare a keyword, folder or UCS result to disk.
        std::unordered_map<Key,int> current;
        current.reserve(catalog.size());
        for(int i=0;i<catalog.size();++i){
            if(!(i%1024) && cancelled())return {};
            auto id=catalog.file(i).id;
            if(!id || !current.emplace(id,i).second)return {};
        }
        std::vector<Key> removed;
        bool removedCover=false;
        s.known.reserve(current.size());
        do{
            if(!((removed.size()+s.known.size())%1024) && cancelled())return {};
            auto id=records.number(0);
            if(current.count(id))s.known.emplace(id,records.number(1));
            else {removed.push_back(id);removedCover|=records.number(1)!=0;}
        }while(records.next());
        s.bulk=true;
        if(!removed.empty() && !cancelled()){
            Statement del(*s.api,s.db,"DELETE FROM files WHERE scope=? AND id=?");
            del.bind(1,s.scope);
            for(size_t i=0;i<removed.size();++i){
                if(i%512==0){
                    if(cancelled())return {};
                    s.exec("BEGIN IMMEDIATE");
                    if(removedCover && i==0)s.exec("INSERT OR IGNORE INTO cleanup VALUES(0,0)");
                }
                del.bind(2,removed[i]);del.write();
                if(i%512==511 || i+1==removed.size())s.exec("COMMIT");
            }
        }
        if(old.empty())return {};
        Order plan;
        plan.provisional=provisional;
        plan.retained.reserve(old.size());
        for(Key id:old){
            auto it=current.find(id);
            if(it==current.end())continue;
            plan.retained.push_back({id,it->second});
            current.erase(it);
        }
        plan.removed=plan.retained.size()!=old.size();
        if(current.size()>128 || cancelled())return {};
        for(auto& [id,i]:current)plan.missing.push_back({id,i});
        return plan;
    }catch(...){s.fail();return {};}
}
// A single SQLite row publishes the whole deduplicated view atomically.
// Store UTF-8 representative paths so thumbnails and clicks can work before
// the host's file index is ready, including a view with zero covers.
bool Store::saveSnapshot(const View& view,const std::vector<CoverRef>& tiles,bool complete){
    flush();
    if(!available() || !view.database.scope || !view.database.revision ||
       view.count<0 || tiles.size()>size_t(view.count))return false;
    auto& s=*impl;
    try{
        std::string data;
        auto put=[&](Key k){data.append(reinterpret_cast<const char*>(&k),sizeof(k));};
        put(tiles.size());
        for(auto& t:tiles){
            if(!t.id || !t.art || t.path.empty() || t.path.size()>131072)return false;
            put(t.id);put(t.art);put(t.path.size());data.append(t.path);
            if(data.size()>256*1024*1024)return false;
        }
        s.exec("BEGIN IMMEDIATE");
        if(view.sort==fileOrder){
            // A forced reread may change the image even when FILE is unchanged.
            Statement stale(*s.api,s.db,"DELETE FROM galleries WHERE scope=?");
            stale.bind(1,view.database.scope);stale.write();
        }
        Statement save(*s.api,s.db,"INSERT OR REPLACE INTO galleries VALUES(?,?,?,?,?,?,?)");
        save.bind(1,view.database.scope);save.bind(2,view.sort);
        save.bind(3,view.database.revision);save.bind(4,view.sample);
        save.bind(5,view.count);save.bind(6,complete);
        save.data(7,data.data(),int(data.size()));save.write();
        s.exec("COMMIT");
        return true;
    }catch(...){s.fail();return false;}
}
// A changed database can still be updated incrementally. Individual
// cached files from a cancelled first scan do not constitute a gallery.
bool Store::hasGallery(Key scope){
    if(!available() || !scope)return false;
    auto& s=*impl;
    try{
        Statement gallery(*s.api,s.db,"SELECT 1 FROM galleries WHERE scope=? "
            "UNION ALL SELECT 1 FROM layouts WHERE scope=? LIMIT 1");
        gallery.bind(1,scope);gallery.bind(2,scope);
        return gallery.next();
    }catch(...){return false;}
}
bool Store::indexed(DatabaseStamp stamp){
    if(!available())return false;
    auto& s=*impl;
    try{
        Statement known(*s.api,s.db,"SELECT 1 FROM galleries WHERE scope=? AND revision=? AND complete=1 LIMIT 1");
        known.bind(1,stamp.scope);known.bind(2,stamp.revision);
        return known.next();
    }catch(...){return false;}
}
std::optional<Snapshot> Store::snapshot(const View& view){
    if(!available() || !view.database.scope || !view.database.revision)return {};
    auto& s=*impl;
    try{
        Statement load(*s.api,s.db,"SELECT sample,complete,tiles,sort FROM galleries "
            "WHERE scope=? AND sort IN (?,?) AND revision=? AND total=? ORDER BY sort DESC");
        load.bind(1,view.database.scope);load.bind(2,view.sort);load.bind(3,fileOrder);
        load.bind(4,view.database.revision);load.bind(5,view.count);
        while(load.next()){
            if(load.number(3)!=fileOrder && load.number(0)!=view.sample)continue;
            Snapshot result;
            result.exact=load.number(1) && load.number(3)==view.sort;
            const auto* p=static_cast<const char*>(load.blob(2));
            const auto n=load.size(2);
            if(!p || n<8 || n>256*1024*1024)return {};
            std::string_view data(p,n);
            auto take=[&](){
                Key k=0;
                if(data.size()>=sizeof(k)){
                    std::memcpy(&k,data.data(),sizeof(k));
                    data.remove_prefix(sizeof(k));
                }
                return k;
            };
            auto count=take();
            if(count>Key(view.count) || count>data.size()/25)return {};
            result.tiles.reserve(size_t(count));
            for(Key i=0;i<count;++i){
                auto id=take(),art=take(),length=take();
                if(!id || !art || !length || length>131072 || length>data.size())return {};
                result.tiles.push_back({id,art,std::string(data.substr(0,length))});
                data.remove_prefix(length);
            }
            if(!data.empty())return {};
            return result;
        }
    }catch(...){/* A missing snapshot must not disable the underlying cache. */}
    return {};
}
void Store::saveOrder(Key scope,Key sort,const std::vector<Key>& ids){
    flush();
    if(!available() || ids.empty() || ids.size()>2000000)return;
    auto& s=*impl;
    try{
        Statement save(*s.api,s.db,sort==fileOrder?
            "INSERT OR IGNORE INTO layouts VALUES(?,?,?)":"INSERT OR REPLACE INTO layouts VALUES(?,?,?)");
        save.bind(1,scope);save.bind(2,sort);save.data(3,ids.data(),int(ids.size()*sizeof(Key)));
        save.write();
    }catch(...){s.fail();}
}
std::optional<Key> Store::lookup(Key scope,Key id){
    if(!available() || !id)return {};
    auto& s=*impl;
    if(s.bulk && scope==s.scope){
        auto it=s.known.find(id);
        if(it!=s.known.end())return it->second;
        return {};
    }
    try{
        Statement file(*s.api,s.db,"SELECT art FROM files WHERE scope=? AND id=?");
        file.bind(1,scope);file.bind(2,id);
        if(file.next())return file.number(0);
    }catch(...){s.fail();}
    return {};
}
Picture Store::load(Key art){
    if(!available() || !art)return {};
    auto& s=*impl;
    try{
        {
            Statement thumb(*s.api,s.db,"SELECT w,h,pixels FROM thumbs WHERE art=?");
            thumb.bind(1,art);
            if(!thumb.next())return {};
            auto w=thumb.number(0),h=thumb.number(1);
            if(w && h && w<=edge && h<=edge && thumb.size(2)==int(w*h*4) && thumb.blob(2)){
                auto image=std::make_shared<Image>();
                image->w=int(w);image->h=int(h);
                image->pixels.resize(size_t(w*h));
                std::memcpy(image->pixels.data(),thumb.blob(2),image->pixels.size()*4);
#ifdef _WIN32
                image->opaque=std::all_of(image->pixels.begin(),image->pixels.end(),[](auto p){return (p>>24)==255;});
#endif
                if(fingerprint(*image)==art)return image;
            }
        }
        Statement del(*s.api,s.db,"DELETE FROM thumbs WHERE art=?");
        del.bind(1,art);del.write();
    }catch(...){s.fail();}
    return {};
}
void Store::put(Key scope,Key id,Key art,const Picture& picture){
    if(!available())return;
    auto& s=*impl;
    s.cleanup.reset();
    if(s.bulk && scope==s.scope && id)s.known[id]=art;
    if(s.writes.empty())s.deadline=Clock::now()+std::chrono::milliseconds(200);
    s.writes.push_back({scope,id,art,picture});
    if(s.writes.size()>=64 || Clock::now()>=s.deadline)flush();
}
}
