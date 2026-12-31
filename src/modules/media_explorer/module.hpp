#pragma once
#include "reaper_plugin.h"
namespace media {
bool startExplorer(reaper_plugin_info_t*);
void stopExplorer();
#if defined(REQUIEM_ENABLE_EXPLORER_FRAME) && defined(_WIN32)
HWND explorerWindow();
#endif

// Implemented by the native Windows or SWELL adapter.
bool initialize(reaper_plugin_info_t*);
void service();
void shutdown();
}
