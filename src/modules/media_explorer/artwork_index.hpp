#pragma once
#include "artwork.hpp"

namespace covers {
using ReadCover=std::function<bool(const std::string&,Picture&,Key&)>;
using WithReader=std::function<void(const std::function<void(const ReadCover&)>&)>;
struct Progress {
    bool active{},paused{},cancelled{},rebuild{};
    int database{},total{},processed{},files{},skipped{},failed{},unreadable{};
    std::string name,message;
};
void configureIndex(std::filesystem::path root,std::filesystem::path config,
                    std::filesystem::path directory,WithReader reader);
void shutdownIndex();
bool indexing(Key scope);
Key indexGeneration(Key scope);
void startIndex(bool rebuild,std::filesystem::path single={});
std::vector<CoverRef> indexPreview(Key scope,size_t offset);
void pauseIndex(bool pause);
void cancelIndex();
Progress indexProgress();
}
