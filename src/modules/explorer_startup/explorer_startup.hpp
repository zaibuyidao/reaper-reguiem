#pragma once
#include "reaper_plugin.h"
#ifdef __APPLE__
#include <string>
#endif

namespace requiem::explorer_startup {
bool initialize(reaper_plugin_info_t* host);
void shutdown();
#ifdef __APPLE__
std::wstring openingLocation(HWND explorer);
#endif
}
