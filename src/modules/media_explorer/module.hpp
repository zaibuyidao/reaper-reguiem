#pragma once
#include "reaper_plugin.h"
namespace media {
bool startExplorer(reaper_plugin_info_t*);
void stopExplorer();

// Implemented by the native Windows or SWELL adapter.
bool initialize(reaper_plugin_info_t*);
void service();
void shutdown();
}
