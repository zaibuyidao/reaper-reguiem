#pragma once
#include "reaper_plugin.h"
namespace media {
bool initialize(reaper_plugin_info_t*);
void service();
void shutdown();
}
