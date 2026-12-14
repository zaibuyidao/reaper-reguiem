#pragma once
#include "artwork_catalog.hpp"
#include "artwork.hpp"
#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>

namespace covers {
Key fingerprint(const Image& image);

// All methods, including open/close, run on the cover worker. SQLite is
// optional at runtime. Disk errors never prevent a normal in-memory scan.
class Store {
public:
    explicit Store(std::filesystem::path directory);
    ~Store();
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    void open(Key active=0);
    // One bounded slice on the idle gallery worker. True requests another.
    bool maintain(const std::filesystem::path& config,const std::filesystem::path& root,
                  Key active,std::int64_t now);
    bool available() const;
    Order prepare(const Catalog& catalog,Key sort,const std::function<bool()>& cancelled);
    std::optional<Key> lookup(Key scope,Key id);
    Picture load(Key art);
    void put(Key scope,Key id,Key art,const Picture& image);
    bool indexed(DatabaseStamp stamp);
    bool hasGallery(Key scope);
    std::optional<Snapshot> snapshot(const View& view);
    bool saveSnapshot(const View& view,const std::vector<CoverRef>& tiles,bool complete);
    void saveOrder(Key scope,Key sort,const std::vector<Key>& order);
    void flush();
    void release();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
