#pragma once
#include "generation.hpp"
#include "peaks.hpp"

namespace media::generation {
namespace fs=std::filesystem;
template<typename T>T api(const char* name){return reinterpret_cast<T>(sound_search::hostFunction(name));}
struct Audio {
    preview_register_t preview{};
    requiem::PeakCache peaks;
    fs::path file;
    std::wstring decoded;
    double seconds{},position{};
    bool playing{};
    void init();
    void shutdown();
    bool load(const fs::path&);
    void pause();
    bool play();
    bool tick();
    void seek(double fraction);
    const char* insert(int target);
    const char* save(HWND);
    void drag(HWND);
};
}
