#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace covers {
using Key=std::uint64_t;
inline Key digest(std::string_view value,Key hash=14695981039346656037ULL){
    for(unsigned char c:value)hash=(hash^c)*1099511628211ULL;
    return hash?hash:1;
}

// Available before the much larger row index has been parsed.
struct DatabaseStamp {
    Key scope{},revision{};
    bool operator==(const DatabaseStamp& b)const{return scope==b.scope && revision==b.revision;}
};
inline Key databaseRevision(std::filesystem::file_time_type stamp,std::uintmax_t size){
    return digest(std::to_string(static_cast<Key>(stamp.time_since_epoch().count()))+"/"+std::to_string(size));
}
struct View {
    DatabaseStamp database;
    Key sort{},sample{};
    int count{};
};
constexpr Key fileOrder=~Key{}; // Background index, before a native view is known.
struct CoverRef {
    Key id,art;
    std::string path;
};
struct Snapshot {
    std::vector<CoverRef> tiles;
    bool exact{};
};

// Immutable view of the existing .ReaperFileList index. Never call a
// ListView API from the cover worker or copy the database's path pool.
struct Catalog {
    std::filesystem::path sourceFile;
    Key scope{},revision{};
    struct File { Key id; std::string_view path; };
    virtual int size() const=0;
    virtual File file(int index) const=0;
    virtual ~Catalog()=default;
};

std::shared_ptr<const Catalog> readCatalog(const std::filesystem::path& file,
                                           const std::function<bool()>& cancelled);

struct Track {
    std::wstring path;
    Key id{},art{};
    // On a cache hit keep just the catalog slot until the tile is visible.
    int index=-1;
    bool operator==(const Track& other) const {
        return id==other.id && art==other.art && index==other.index && (index>=0 || path==other.path);
    }
};

// A cached order contains file identities, including tracks with no cover.
// The worker removes vanished records. Find sparse additions by probing
// native rows, without a 400,000-row walk on the UI thread.
struct Order {
    struct Slot { Key id; int index; };
    struct Addition { int row; Slot file; };
    std::vector<Slot> retained,missing;
    std::vector<Addition> added;
    bool removed{},provisional{};
    int low{},high=-1,probe{};
    enum Result { Pending, Replay, ReadRows };
    template<class Read,class Expired>
    Result validate(int count,Read read,Expired expired){
        if(retained.empty() || int(retained.size()+missing.size()+added.size())!=count)return ReadRows;
        while(!missing.empty()){
            int offset=int(added.size());
            if(high<0)high=int(retained.size());
            if(low<high){
                int mid=low+(high-low)/2;
                if(read(mid+offset)==retained[mid].id)low=mid+1;
                else high=mid;
            }else{
                int row=low+offset;
                Key id=read(row);
                auto it=std::find_if(missing.begin(),missing.end(),[&](auto s){return s.id==id;});
                if(it==missing.end())return ReadRows;
                added.push_back({row,*it});
                missing.erase(it);
                high=-1;
            }
            if(expired())return Pending;
        }
        // A different native sort, grouping or view must not inherit an
        // unrelated order. Check all small lists and spread probes on large ones.
        const int checks=std::min(count,64);
        while(probe<checks){
            int row=checks==1?0:int(std::int64_t(probe)*(count-1)/(checks-1));
            auto it=std::lower_bound(added.begin(),added.end(),row,
                [](auto& a,int r){return a.row<r;});
            Key want=it!=added.end() && it->row==row?it->file.id:retained[row-(it-added.begin())].id;
            if(read(row)!=want)return ReadRows;
            ++probe;
            if(expired())return Pending;
        }
        return Replay;
    }
    Slot at(int row,size_t& inserted) const {
        if(inserted<added.size() && added[inserted].row==row)return added[inserted++].file;
        return retained[row-inserted];
    }
};
}
