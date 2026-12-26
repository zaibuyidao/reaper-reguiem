#pragma once

struct reaper_plugin_info_t;

namespace requiem::midi_editors {
bool initialize(reaper_plugin_info_t* host);
void service();
void shutdown();
}
