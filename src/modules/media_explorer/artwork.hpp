#pragma once
#include "reaper_plugin.h"
#include "artwork_fit.hpp"
#include "artwork_catalog.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace covers {
struct Image {
    int w{},h{};
#ifdef _WIN32
    bool opaque{};
#endif
    std::vector<uint32_t> pixels; // top-down premultiplied BGRA
};
using Picture=std::shared_ptr<const Image>;
constexpr int edge=160;
Picture decode(const std::vector<unsigned char>& bytes);
#ifdef __linux__
void paint(HDC dc,const Image& image,RECT dest,int header=0);
#else
void paint(HDC dc,const Image& image,RECT dest);
#endif
void init(void* (*get)(const char*));
void visible(const std::vector<std::wstring>& paths);
void preview(const std::wstring& path);
void metadata(const std::wstring& path);
Picture find(const std::wstring& path);
// Scan ordered batches below preview and viewport work. Only the paths of
// distinct covers survive eviction of the underlying thumbnail.
void setGalleryActive(bool active);
void resetGallery();
bool galleryHasRoom();
struct RestoredGallery {
    std::vector<Track> paths;
    bool exact{},needsConsent{},updating{};
};
void restoreGallery(View view);
std::unique_ptr<RestoredGallery> takeRestoredGallery();
void beginGallery(std::shared_ptr<const Catalog> catalog,bool full,View view);
std::unique_ptr<Order> takeOrder();
void replayOrder(std::unique_ptr<Order> order);
void scanGallery(std::vector<Track> paths,bool last);
std::vector<Track> takeGallery(bool& finished,int& processed);
void galleryViewport(const std::vector<Track>& paths);
bool changed();
void shutdown();
}
