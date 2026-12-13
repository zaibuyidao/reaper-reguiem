#pragma once
#include "reaper_plugin.h"
#include <cstddef>

namespace media::ucs_menu {
void init(reaper_plugin_info_t* info);
size_t language();
bool sideBySide();
bool owns(unsigned id);
bool append(HMENU root);
HMENU submenu(HMENU root);
HMENU languageMenu(HMENU root);
void checks(HMENU root);
bool command(HWND explorer,unsigned id);
}
