#pragma once

struct reaper_plugin_info_t;

namespace requiem::advanced_solo {
bool initialize(reaper_plugin_info_t* host);
void service();
void shutdown();
}
