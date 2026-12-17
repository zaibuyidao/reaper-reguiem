#pragma once
#include "client.hpp"

namespace eleven {
struct Library {
    fs::path resource,root;
    std::vector<fs::path> previous;
    std::optional<bool> addShortcut; // Older settings had no saved preference.

    Library(fs::path resource,const std::string& settings);
    fs::path defaultRoot()const;
    fs::path directory(bool voice)const;
    void change(fs::path folder);
    std::string settings()const;
    std::vector<fs::path> files(bool voice)const;
};
bool sameFolder(const fs::path&,const fs::path&);
// A failed read must not be interpreted as an empty shortcut list.
std::optional<bool> hasShortcut(const fs::path& ini,const std::string& section,const fs::path& folder);
}
