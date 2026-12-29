#pragma once
#include "search_state.hpp"
#include "sidebar_state.hpp"
#include "similarity/state.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace media::browser_tabs {
struct Selection {
    int index{};
    std::wstring name;
};
struct Tab {
    std::wstring location,address,name;
    search_tags::State search;
    sidebar::State side;
    similarity::State similar;
    std::vector<Selection> selected;
    int top{},sort{},selectAll{};
    bool metadata=true;
};
struct Session {
    std::vector<Tab> tabs;
    int current{};
    Tab& active(){return tabs[current];}
};
Session load(const std::filesystem::path& path);
bool save(const std::filesystem::path& path,const Session& session);
}
