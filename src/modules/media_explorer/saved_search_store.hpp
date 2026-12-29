#pragma once
#include "search_state.hpp"
#include "similarity/state.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace media::saved_searches {
struct Entry {
    std::wstring location,address,alias;
    search_tags::State search;
    similarity::State similar;
};
// A missing file is an empty collection. A failed read leaves entries intact.
bool load(const std::filesystem::path& path,std::vector<Entry>& entries);
bool save(const std::filesystem::path& path,const std::vector<Entry>& entries);
}
