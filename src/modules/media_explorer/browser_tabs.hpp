#pragma once
#include "reaper_plugin.h"

namespace requiem { class RowResolver; }

namespace media::browser_tabs {
void init(reaper_plugin_info_t* host,const char* path,requiem::RowResolver& rows);
bool enabled();
bool restoringSelection();
void searchRecalled();
void toggle(HWND explorer);
void update(HWND explorer);
void detach();
void shutdown();
}
