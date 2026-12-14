#pragma once
#include "reaper_plugin.h"
#include <filesystem>

namespace media::artwork_menu {
bool owns(unsigned id);
bool append(HMENU root);
HMENU submenu(HMENU root);
bool command(HWND owner,unsigned id);
bool confirmIndex(HWND owner);
void buildIndex(HWND owner,const std::filesystem::path& file);
void shutdown();
}
