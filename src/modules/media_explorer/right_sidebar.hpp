#pragma once
#include "reaper_plugin.h"

namespace requiem { class RowResolver; }

namespace media::right_sidebar {
void init(reaper_plugin_info_t* info);
bool enabled();
bool dragging();
void toggle();
void invalidateRows();
int fullRight(int right);
void relayout();
void update(HWND owner,HWND list,requiem::RowResolver& rows);
void detach();
}
