#pragma once
#include "reaper_plugin.h"

namespace requiem::explorer_frame {
#ifdef _WIN32
bool initialize(reaper_plugin_info_t* host);
void update(HWND explorer);
void shutdown();
#elif defined(__APPLE__)
bool minimized(HWND explorer);
#endif
}
