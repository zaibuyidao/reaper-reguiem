#pragma once
#include "reaper_plugin.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace covers { struct Catalog; struct DatabaseStamp; }
namespace requiem {
struct DatabaseFolder;
// All public methods run on the source list's UI thread. File I/O belongs to the worker.
class RowResolver {
public:
    using ToggleState = int (*)(int, int);
    RowResolver();
    ~RowResolver();
    RowResolver(const RowResolver&) = delete;
    RowResolver& operator=(const RowResolver&) = delete;
    void reset(HWND explorer, HWND list, const wchar_t* resourceDir, ToggleState toggle = nullptr);
    // Call from the extension unload callback before Windows enters the DLL loader lock.
    void shutdown();
    // Call before a visible-row scan. True when location, search mode or catalog has changed.
    bool refresh();
    bool indexPending() const;
    std::uint64_t indexVersion() const;
    bool browsingDatabase();
    std::shared_ptr<const DatabaseFolder> databaseFolders();
    covers::DatabaseStamp artworkDatabase() const;
    std::uint64_t artworkSample(int count) const;
    std::shared_ptr<const covers::Catalog> artworkCatalog() const;
    std::wstring path(int row,std::uint64_t* identity=nullptr) const;
    std::wstring location() const;
    std::wstring address() const;
    std::wstring rowName(int row) const;
    std::wstring search() const;
    struct Database {
        std::wstring name,label;
        bool matches(const std::wstring& location) const;
    };
    // A completed lookup with an empty name means ordinary folder browsing.
    void requestDatabase(const std::wstring& file,const std::wstring& origin);
    std::optional<Database> takeDatabase();
    void sortByArtwork();
    bool readingMetadata() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
