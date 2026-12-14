#pragma once
#include "reaper_plugin.h"

namespace media::artwork_menu {
bool owns(unsigned id);
bool append(HMENU root);
HMENU submenu(HMENU root);
bool command(HWND owner,unsigned id);
void shutdown();
}
