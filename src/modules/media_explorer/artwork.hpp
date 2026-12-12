#pragma once
#include "reaper_plugin.h"
#include "artwork_fit.hpp"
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
constexpr int edge=128;
Picture decode(const std::vector<unsigned char>& bytes);
#ifdef __linux__
void paint(HDC dc,const Image& image,RECT bounds,int header);
#elif defined(_WIN32)
void paint(HDC dc,const Image& image,RECT bounds);
#endif
void init(void* (*get)(const char*));
void visible(const std::vector<std::wstring>& paths);
Picture find(const std::wstring& path);
bool changed();
void shutdown();
}
