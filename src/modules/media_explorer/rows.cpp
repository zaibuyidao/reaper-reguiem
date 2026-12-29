#include "rows.hpp"
#include "artwork_registry.hpp"
#include "explorer_config.hpp"
#include "database_folders.hpp"
#include "columns.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace requiem {
namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
}}
#include "row_io.hpp"
namespace requiem { namespace {
// Database keys use the original spelling returned by the host; hashing is only a lookup
// accelerator. Every candidate is checked against the full visible component suffix.
std::uint64_t leafHash(std::wstring_view s) {
    std::uint64_t h=14695981039346656037ULL;
    for (auto c:s) { if (c>=L'a' && c<=L'z') c-=32; h^=static_cast<unsigned>(c); h*=1099511628211ULL; }
    return h;
}
constexpr std::uint32_t unknownLayout=1u<<31;
// Read one REAPER token without treating slashes in metadata as path separators.
std::string_view nextField(std::string_view& line) {
    auto start=line.find_first_not_of(" \t\r\n");
    if(start==line.npos){line={};return {};}
    const char quote=line[start];
    const bool quoted=quote=='"' || quote=='\'' || quote=='`';
    if(quoted)++start;
    auto end=quoted?line.find(quote,start):line.find_first_of(" \t\r\n",start);
    if(quoted && end==line.npos){line={};return {};}
    auto field=line.substr(start,end-start);
    line=end==line.npos?std::string_view{}:line.substr(end+(quoted?1:0));
    return field;
}
struct Record {
    std::uint64_t hash;
    std::uint32_t offset,length;
    std::uint32_t duration{},album{};
    covers::Key stamp{};
};
struct Index : covers::Catalog {
    int size() const override {return int(entries.size());}
    File file(int index) const override {
        auto& r=entries[index];
        if(r.length&unknownLayout)return {};
        auto path=std::string_view(names).substr(r.offset,r.length);
        return {covers::digest(path,r.stamp),path};
    }
    std::shared_ptr<DatabaseFolder> folders=std::make_shared<DatabaseFolder>();
    std::string names;
    std::vector<Record> entries;
    // Keep the original DATA values in one bounded pool. Consecutive tracks
    // typically share an album, so store that value only once per run.
    std::string values=std::string(1,'\0');
    std::uint32_t lastAlbum{};
    void metadata(std::string_view line) {
        auto& record=entries.back();
        while(!line.empty()){
            auto field=nextField(line);
            if(field.substr(0,2)=="j:")record.stamp=covers::digest(field,record.stamp);
            if(field.size()<3 || field[1]!=':' || (field[0]!='l' && field[0]!='b'))continue;
            auto value=field.substr(2);
            if(value.size()>4096 || values.size()+value.size()+1>64*1024*1024)continue;
            if(field[0]=='b' && value==values.c_str()+lastAlbum){
                record.album=lastAlbum;
                continue;
            }
            auto offset=static_cast<std::uint32_t>(values.size());
            values.append(value);
            values.push_back('\0');
            if(field[0]=='l')record.duration=offset;
            else record.album=lastAlbum=offset;
        }
    }
    std::wstring lookup(std::wstring_view visible,HWND list=nullptr,int row=-1,covers::Key* id=nullptr) const {
        auto i=visible.find_last_of(wchar_t(sep));
        auto hash=leafHash(visible.substr(i == visible.npos ? 0 : i+1));
        auto it=std::lower_bound(entries.begin(),entries.end(),hash,
            [](const Record& entry, std::uint64_t key){return entry.hash < key;});
        // Only inspect native cells after two distinct paths match the
        // displayed suffix. Sorting and filtering can reorder the rows.
        std::wstring found,duration,album;
        const Record* chosen=nullptr;
        bool compareMetadata=false;
        auto compatible=[&](const Record& r){
            return (!r.duration || duration.empty() || equal(wide(values.c_str()+r.duration),duration)) &&
                   (!r.album || album.empty() || equal(wide(values.c_str()+r.album),album));
        };
        for (;it!=entries.end() && it->hash==hash;++it) {
            auto candidate=wide(std::string_view(names).substr(it->offset,it->length & ~unknownLayout));
            if (candidate.size()<visible.size()) continue;
            auto start=candidate.size()-visible.size();
            if (start && candidate[start-1]!=wchar_t(sep)) continue;
            if (!equal(std::wstring_view(candidate).substr(start),visible)) continue;
            if (it->length & unknownLayout) return {};
            if(chosen && equal(found,candidate))continue;
            if(chosen && !compareMetadata){
                if(!list || row<0)return {};
                duration=cell(list,row,19);
                album=cell(list,row,6);
                compareMetadata=true;
                if(!compatible(*chosen)){chosen=nullptr;found.clear();}
            }
            // Missing data cannot rule a candidate out. Never pick the
            // first path if two different files still fit the row.
            if(compareMetadata && !compatible(*it))continue;
            if(chosen)return {};
            chosen=&*it;
            found=std::move(candidate);
        }
        if(id && chosen)*id=file(int(chosen-entries.data())).id;
        return found;
    }
};
std::string token(std::string_view line,std::string_view* tail=nullptr) {
    std::string value(nextField(line));
    if(tail)*tail=line;
    slashes(value);
    return value;
}
// Only plain file records are mapped to whole-file peaks. The two reserved fields must
// match the verified native layout; BWF start time is separate DATA metadata.
bool plainFile(std::string_view tail) {
    std::array<std::string_view,4> fields{};
    unsigned count=0;
    while (true) {
        size_t i=tail.find_first_not_of(" \t\r\n");
        if (i==tail.npos) break;
        tail.remove_prefix(i);
        size_t end=tail.find_first_of(" \t\r\n");
        if(count>=fields.size())return false;
        auto field=tail.substr(0,end);
        if(field.empty() || field.find_first_not_of("0123456789")!=field.npos)return false;
        fields[count++]=field;
        if(end==tail.npos)break;
        tail.remove_prefix(end);
    }
    return (count==3 || count==4) && fields[1]=="0" && (count==3 || fields[3]=="0");
}
using Database=RowResolver::Database;
std::vector<Database> databases(const std::wstring& resource,bool includeAbsolute=false) {
    std::ifstream ini(nativePath(resource)/"reaper.ini",std::ios::binary);
    // Shortcut order is numeric, including when there are more than ten entries.
    std::map<int,std::string> slots,labels;
    int count=-1;
    bool inSection=false;
    for (std::string line;std::getline(ini,line);) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (line.size()>=3 && line.compare(0,3,"\xef\xbb\xbf")==0) line.erase(0,3);
        if (!line.empty() && line.front()=='[') { inSection=line==media::explorerSection; continue; }
        if (!inSection) continue;
        if (line.compare(0,12,"NbShortcuts=")==0) {
            std::from_chars(line.data()+12,line.data()+line.size(),count);
            continue;
        }
        if (line.compare(0,8,"Shortcut")!=0) continue;
        auto eq=line.find('=');
        size_t pos=line.size()>8 && line[8]=='T' ? 9 : 8;
        if (eq==line.npos || pos>=eq || line.find_first_not_of("0123456789",pos)!=eq) continue;
        int slot{};
        if (std::from_chars(line.data()+pos,line.data()+eq,slot).ec==std::errc{})
            (pos==9?labels:slots)[slot]=line.substr(eq+1);
    }
    std::vector<Database> result;
    for (auto& slot:slots) {
        if (count>=0 && slot.first>=count) break;
        fs::path name=nativePath(wide(slot.second));
        if ((name.has_parent_path() && !(includeAbsolute && name.is_absolute())) ||
            !equal(widePath(name.extension()),L".ReaperFileList")) continue;
        auto label=labels.find(slot.first);
        result.push_back({widePath(name),label==labels.end()?L"DB: "+widePath(name.stem()):wide(label->second)});
    }
    return result;
}
// REAPER shows the same location for shortcuts with identical labels. Count
// only matching roots, since built-in tree items can precede the shortcuts.
int selectedOccurrence(HWND tree,HTREEITEM selected,const std::wstring& location) {
    if (!selected || TreeView_GetParent(tree,selected)) return -1;
    TVITEM item{};
    item.mask=TVIF_HANDLE|TVIF_TEXT;
#ifdef _WIN32
    wchar_t text[4096]{};
#else
    char text[4096]{};
#endif
    item.pszText=text;
    item.cchTextMax=4096;
    int occurrence=0;
    for (auto node=TreeView_GetRoot(tree);node;node=TreeView_GetNextSibling(tree,node)) {
        item.hItem=node;
        if (!TreeView_GetItem(tree,&item)) return -1;
#ifdef _WIN32
        bool matches=equal(text,location);
#else
        bool matches=equal(wide(text),location);
#endif
        if (node==selected) return matches?occurrence:-1;
        if (matches) ++occurrence;
    }
    return -1;
}
fs::path databaseFile(const std::wstring& resource, const std::wstring& location,
                      const std::vector<Database>& shortcuts,int occurrence=-1) {
    const Database* match=nullptr;
    int index=0;
    for (const auto& db:shortcuts) {
        if (equal(db.name,location)) return nativePath(resource)/"MediaDB"/nativePath(db.name);
        if (!equal(db.label,location)) continue;
        if (!match || index==occurrence) match=&db;
        ++index;
    }
    if (match) return nativePath(resource)/"MediaDB"/nativePath(match->name);

    // Media Explorer can open a copied database without a shortcut. In that
    // case its location is "DB: <filename without extension>".
    constexpr std::wstring_view prefix=L"DB: ";
    constexpr std::wstring_view extension=L".ReaperFileList";
    std::wstring name=location;
    if (equal(std::wstring_view(location).substr(0,prefix.size()),prefix)) {
        name.erase(0,prefix.size());
        if (name.empty() || name==L"." || name==L"..") return {};
        name+=extension;
    } else if (name.size()<=extension.size() ||
               !equal(std::wstring_view(name).substr(name.size()-extension.size()),extension)) {
        return {};
    }
    // Only probe a single filename directly under MediaDB, never a path.
    if (name.find_first_of(L"/\\:")!=name.npos || !usable(name)) return {};
    return nativePath(resource)/"MediaDB"/nativePath(name);
}
template<typename Cancel,typename Visit,typename Data>
bool readFiles(const fs::path& file,Cancel cancelled,Visit visit,Data data) {
    std::ifstream stream(file,std::ios::binary);
    if (!stream) return false;
    std::string base;
    std::uint64_t n=0;
    bool haveFile=false;
    for (std::string line;std::getline(stream,line);) {
        if ((++n % 256)==0 && cancelled()) return false;
        if(line.compare(0,5,"DATA ")==0){
            if(haveFile)data(std::string_view(line).substr(5));
            continue;
        }
        haveFile=false;
        if (line.compare(0,5,"PATH ")==0) { base=token(std::string_view(line).substr(5));continue; }
        if (line.compare(0,5,"FILE ")!=0) continue;
        std::string_view fields;
        auto name=token(std::string_view(line).substr(5),&fields);
        if (name.empty()) continue;
        if (!absolute(std::string_view(name))) {
            if (!absolute(std::string_view(base)) || name[0]==sep) continue;
            name=base+(base.back()==sep?"":std::string(1,sep))+name;
        }
        if (!visit(name,fields))return false;
        haveFile=true;
    }
    return stream.eof() && !cancelled();
}
template<typename Cancel>
std::shared_ptr<Index> readIndex(const fs::path& file, Cancel cancelled,bool forRows=true) {
    auto idx=std::make_shared<Index>();
    idx->sourceFile=file;
    idx->scope=covers::databaseScope(file);
    std::string lastDirectory;
    bool indexed=false;
    if(!readFiles(file,cancelled,[&](const std::string& name,std::string_view fields){
        indexed=false;
        if (idx->names.size()+name.size()>192ULL*1024*1024 || idx->entries.size()>=2000000) return false;
        auto pos=name.find_last_of(sep);
        auto leaf=wide(std::string_view(name).substr(pos==name.npos ? 0 : pos+1));
        if (leaf.empty()) return true;
        if(forRows && pos!=name.npos && (lastDirectory.size()!=pos+1 || name.compare(0,pos+1,lastDirectory)!=0)){
            lastDirectory.assign(name,0,pos+1);
            idx->folders->add(wide(lastDirectory));
        }
        auto bytes=static_cast<std::uint32_t>(name.size());
        if(!plainFile(fields)) bytes|=unknownLayout;
        idx->entries.push_back({leafHash(leaf),static_cast<std::uint32_t>(idx->names.size()),bytes});
        // FILE includes size and modification time. A metadata refresh can
        // also change the embedded image descriptor without changing the path.
        idx->entries.back().stamp=covers::digest(fields);
        idx->names.append(name);
        indexed=true;
        return true;
    },[&](std::string_view data){
        if(indexed)idx->metadata(data);
    }))return {};
    if(forRows)std::sort(idx->entries.begin(),idx->entries.end(),[](const Record& a,const Record& b){return a.hash<b.hash;});
    return idx;
}
template<typename Cancel>
Database findDatabase(const std::wstring& resource,const std::wstring& file,
                      const std::wstring& origin,const std::wstring& current,Cancel cancelled) {
    auto dbs=databases(resource);
    // Prefer the database that supplied the preview, even after browsing away.
    for(const auto& location:{current,origin}){
        if(location.empty() || absolute(std::wstring_view(location)))continue;
        auto path=databaseFile(resource,location,dbs);
        if(path.empty())continue;
        auto name=widePath(path.filename());
        auto it=std::find_if(dbs.begin(),dbs.end(),[&](const auto& db){return equal(db.name,name);});
        if(it==dbs.end())dbs.insert(dbs.begin(),{name,location});
        else std::rotate(dbs.begin(),it,it+1);
    }
    for(const auto& db:dbs){
        if(cancelled())break;
        bool match=false;
        readFiles(nativePath(resource)/"MediaDB"/nativePath(db.name),cancelled,
            [&](const std::string& name,std::string_view){
                match=equal(wide(name),file);
                return !match;
            },[](std::string_view){});
        if(match)return db;
    }
    return {};
}
} // namespace

bool RowResolver::Database::matches(const std::wstring& location) const {
    if(equal(location,label) || equal(location,name))return true;
    // SWELL may display "DB: <stem>" even when a shortcut has a custom label.
    auto dot=name.find_last_of(L'.');
    return dot!=name.npos && equal(location,L"DB: "+name.substr(0,dot));
}

struct RowResolver::Impl {
    HWND explorer{},list{};
    RowResolver::ToggleState toggle{};
    std::wstring resource,location,query;
    HTREEITEM selection{};
    int occurrence=-1,wantOccurrence=-1;
    bool reading{};
    int recursive{-1},leading{-1};
    std::atomic<std::uint64_t> revision{0};
    std::atomic<bool> database{false};
    std::mutex mutex;
    std::condition_variable changed;
    bool stopping=false;
    std::wstring wantResource,wantLocation;
    std::shared_ptr<const Index> ready,active;
    covers::DatabaseStamp stampReady,stampActive;
    struct Lookup { std::wstring file,origin,current; };
    std::optional<Lookup> lookup;
    std::optional<Database> answer;
    std::atomic<uint64_t> lookupId{};
    std::atomic<std::uint64_t> published{};
    std::uint64_t consumed{};
    std::thread worker;
    Impl():worker([this]{run();}) {}
    ~Impl() {
        {std::lock_guard lock(mutex);stopping=true;++revision;++lookupId;}
        changed.notify_one();
        if (worker.joinable()) worker.join();
    }
    void request() {
        {std::lock_guard lock(mutex);
         ++revision; wantResource=resource; wantLocation=absolute(std::wstring_view(location)) ? L"" : location;
         wantOccurrence=occurrence;
         database=equal(std::wstring_view(wantLocation).substr(0,4),L"DB: ");
         stampReady={}; ready.reset(); ++published; active.reset();}
        changed.notify_one();
    }
    bool refreshIndex(std::wstring next){
        slashes(next);
        bool moved=location!=next;
        auto tree=next.empty() || absolute(std::wstring_view(next)) ? nullptr : GetDlgItem(explorer,1000);
        auto selected=tree ? selectedShortcut(tree) : nullptr;
        if(moved || selection!=selected){
            selection=selected;
            auto index=selectedOccurrence(tree,selected,next);
            // A temporary loss of selection while the tree rebuilds is not a navigation.
            if(moved || (index>=0 && occurrence!=index)){
                location=std::move(next);
                occurrence=index;
                request();
                moved=true;
            }
        }
        std::lock_guard lock(mutex);
        if(consumed==published)return moved;
        consumed=published;
        active=ready;
        stampActive=stampReady;
        return true;
    }
    void run() {
        std::uint64_t current=0;
        fs::path lastFile;
        fs::file_time_type stamp{};
        std::uintmax_t bytes=0;
        for (;;) {
            std::unique_lock lock(mutex);
            auto work=[&]{return stopping || current!=revision || lookup.has_value();};
            if (wantLocation.empty()) changed.wait(lock,work);
            else changed.wait_for(lock,2s,work);
            if (stopping) return;
            if(lookup){
                auto job=std::move(*lookup);
                lookup.reset();
                auto id=lookupId.load();
                auto dir=wantResource;
                lock.unlock();
                Database db;
                try {db=findDatabase(dir,job.file,job.origin,job.current,[&]{return id!=lookupId;});}
                catch(...){}
                lock.lock();
                if(id==lookupId)answer=std::move(db);
                continue;
            }
            bool moved=current!=revision;
            current=revision;
            auto loc=wantLocation,dir=wantResource;
            int index=wantOccurrence;
            lock.unlock();
            if (moved) lastFile.clear();
            if (loc.empty()) continue;
            try {
                auto file=databaseFile(dir,loc,databases(dir),index);
                std::error_code ec;
                auto mtime=fs::last_write_time(file,ec);
                if (ec) file.clear();
                auto size=file.empty()?0:fs::file_size(file,ec);
                if (!moved && file==lastFile && mtime==stamp && size==bytes) continue;
                // Do not serve a pre-refresh snapshot while a modified database is being re-read.
                {
                    std::lock_guard guard(mutex);
                    if(current!=revision)continue;
                    // Custom shortcut labels may lack the DB prefix. Publish
                    // the mode before reading any rows, even for an empty DB.
                    database=!file.empty();
                    stampReady=file.empty()?covers::DatabaseStamp{}:
                        covers::DatabaseStamp{covers::databaseScope(file),covers::databaseRevision(mtime,size)};
                    ready.reset();
                    ++published;
                }
                auto result=file.empty()?nullptr:readIndex(file,[&]{return current!=revision;});
                if (!file.empty() && (fs::last_write_time(file,ec)!=mtime || ec || fs::file_size(file,ec)!=size || ec)) continue;
                std::lock_guard guard(mutex);
                if (current!=revision) continue;
                if(result)result->revision=stampReady.revision;
                ready=std::move(result);++published; lastFile=file;stamp=mtime;bytes=size;
            } catch (...) { std::lock_guard guard(mutex); if(current==revision){ready.reset();++published;} }
        }
    }
};
RowResolver::RowResolver()=default;
RowResolver::~RowResolver()=default;
void RowResolver::shutdown() { impl_.reset(); }
std::wstring RowResolver::location() const {return impl_?title(GetDlgItem(impl_->explorer,1002)):L"";}
std::wstring RowResolver::rowName(int row) const {return impl_?cell(impl_->list,row,0):L"";}
std::wstring RowResolver::address() const {
    auto label=location();
    if(!impl_ || label.empty() || absolute(std::wstring_view(label)))return label;
    auto& x=*impl_;
    if(x.active && equal(x.location,label) && !x.active->sourceFile.empty())
        return widePath(x.active->sourceFile.filename());
    // A switch can happen before the worker has indexed even the first row.
    // Resolve shortcut captions locally without probing the media drive.
    auto tree=GetDlgItem(x.explorer,1000);
    int occurrence=tree?selectedOccurrence(tree,selectedShortcut(tree),label):-1;
    auto file=databaseFile(x.resource,label,databases(x.resource,true),occurrence);
    if(file.empty())return label;
    return widePath(file.parent_path()==nativePath(x.resource)/"MediaDB"?file.filename():file);
}
std::wstring RowResolver::search() const {return impl_?title(GetDlgItem(impl_->explorer,1015)):L"";}
void RowResolver::requestDatabase(const std::wstring& file,const std::wstring& origin) {
    if(!impl_)return;
    auto& x=*impl_;
    auto location=this->location();
    const bool indexed=x.active && equal(x.location,location) &&
        (equal(origin,location) || absolute(std::wstring_view(origin))) && !x.active->lookup(file).empty();
    std::lock_guard lock(x.mutex);
    ++x.lookupId;
    x.answer.reset();
    x.lookup.reset();
    if(indexed)x.answer=Database{location,location};
    else {
        x.lookup=Impl::Lookup{file,origin,location};
        x.changed.notify_one();
    }
}
std::optional<RowResolver::Database> RowResolver::takeDatabase() {
    if(!impl_)return {};
    std::lock_guard lock(impl_->mutex);
    auto result=std::move(impl_->answer);
    impl_->answer.reset();
    return result;
}
void RowResolver::reset(HWND explorer,HWND list,const wchar_t* resource,ToggleState toggle) {
    if (!impl_) {
        if (!explorer || !list) return;
        impl_=std::make_unique<Impl>();
    }
    auto& x=*impl_;x.explorer=explorer;x.list=list;x.resource=resource?resource:L"";x.toggle=toggle;
    x.location.clear();x.query.clear();x.request();
}
bool RowResolver::refresh() {
    if (!impl_) return false;
    auto& x=*impl_;
    bool moved=x.refreshIndex(location());
    auto query=search();
    int recursive=x.toggle?x.toggle(32063,42019):-1;
    int leading=x.toggle?x.toggle(32063,42134):-1;
    bool changed=moved || query!=x.query || recursive!=x.recursive || leading!=x.leading;
    x.query=std::move(query);x.recursive=recursive;x.leading=leading;
    return changed;
}
bool RowResolver::indexPending() const {return impl_ && impl_->published!=impl_->consumed;}
std::uint64_t RowResolver::indexVersion() const {return impl_?impl_->consumed:0;}
bool RowResolver::browsingDatabase(){
    if(!impl_)return false;
    impl_->refreshIndex(location());
    return impl_->database;
}
std::shared_ptr<const DatabaseFolder> RowResolver::databaseFolders(){
    // The file columns may both be hidden, so no row scan is guaranteed.
    if(!impl_)return {};
    impl_->refreshIndex(location());
    if(!impl_->active || impl_->active->folders->children.empty())return {};
    return impl_->active->folders;
}
bool RowResolver::readingMetadata() const {return impl_ && impl_->reading;}
void RowResolver::sortByArtwork(){
    if(!impl_ || readingMetadata())return;
    auto& x=*impl_;
    const auto list=x.list,explorer=x.explorer;
    if(!list || Header_GetItemCount(ListView_GetHeader(list))<=media::imageSubitem ||
       media::extensionAt(media::imageSubitem))return;
    refresh();
    // Folder views can have no cached metadata at all. Ask REAPER to read
    // only unscanned media on explicit sort, never on scroll or in a database.
    if(absolute(std::wstring_view(x.location))) {
        constexpr int lengthColumn=19,readMetadata=42076;
        int n=ListView_GetItemCount(list);
        std::vector<int> select,deselect;
        bool missing=false;
        for(int row=0;row<n;++row){
            bool needs=cell(list,row,lengthColumn).empty() && cell(list,row,media::imageSubitem).empty()
                       && !path(row).empty();
            missing|=needs;
            bool selected=(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED)!=0;
            if(needs!=selected)(needs?select:deselect).push_back(row);
        }
        if(missing){
            x.reading=true;
            auto mark=[&](const std::vector<int>& items,bool on){
                for(int row:items)ListView_SetItemState(list,row,on?LVIS_SELECTED:0,LVIS_SELECTED);
            };
            mark(deselect,false);mark(select,true);
            SendMessage(explorer,WM_COMMAND,readMetadata,0);
            if(x.list==list && IsWindow(list) && ListView_GetItemCount(list)==n){
                mark(select,false);mark(deselect,true);
            }
            x.reading=false;
        }
    }
    if(x.list!=list || !IsWindow(list))return;
    NMLISTVIEW click{};
    click.hdr.hwndFrom=list;click.hdr.idFrom=1001;click.hdr.code=LVN_COLUMNCLICK;
    click.iItem=-1;click.iSubItem=media::imageSubitem;
    SendMessage(explorer,WM_NOTIFY,click.hdr.idFrom,LPARAM(&click));
}
covers::DatabaseStamp RowResolver::artworkDatabase() const {
    return impl_?impl_->stampActive:covers::DatabaseStamp{};
}
std::uint64_t RowResolver::artworkSample(int count) const {
    // Check native order without consulting the still-loading row index.
    covers::Key key=1;
    int checks=std::min(count,12);
    for(int i=0;i<checks;++i){
        int row=checks==1?0:int(std::int64_t(i)*(count-1)/(checks-1));
        auto name=cell(impl_->list,row,0);
        if(name.empty())return 0;
        key=covers::digest({reinterpret_cast<const char*>(name.data()),name.size()*sizeof(wchar_t)},key);
    }
    return key;
}
std::shared_ptr<const covers::Catalog> RowResolver::artworkCatalog() const {
    return impl_?impl_->active:nullptr;
}
std::wstring RowResolver::path(int row,std::uint64_t* identity) const {
    if(identity)*identity=0;
    if (!impl_) return {};
    auto& x=*impl_;
    if (row<0 || !x.list) return {};
    auto name=cell(x.list,row,0);
    auto type=cell(x.list,row,3);
    slashes(name);
    if (!usable(name) || type.empty() || type.size()>16 ||
        type.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=type.npos) return {};
    auto ext=L"."+type;
    if (name.size()<=ext.size() || !equal(std::wstring_view(name).substr(name.size()-ext.size()),ext))
        name+=ext;
    if (!absolute(std::wstring_view(x.location)))
        return x.active ? x.active->lookup(name,x.list,row,identity) : std::wstring{};
    if (absolute(std::wstring_view(name))) return name;
    if (name.front()==wchar_t(sep)) return {};
    // Folder search without leading paths can hide a parent directory. Never guess between
    // a direct child and a same-name match in another folder.
    if (!x.query.empty() && x.recursive!=0 && x.leading!=1 && name.find(wchar_t(sep))==name.npos) return {};
    return x.location+(x.location.back()==wchar_t(sep)?L"":std::wstring(1,sep))+name;
}
} // namespace requiem

std::shared_ptr<const covers::Catalog> covers::readCatalog(const std::filesystem::path& file,
                                                         const std::function<bool()>& cancelled){
    auto stamp=std::filesystem::last_write_time(file);
    auto size=std::filesystem::file_size(file);
    auto catalog=requiem::readIndex(file,cancelled,false);
    if(!catalog || std::filesystem::last_write_time(file)!=stamp || std::filesystem::file_size(file)!=size)return {};
    catalog->revision=databaseRevision(stamp,size);
    return catalog;
}
