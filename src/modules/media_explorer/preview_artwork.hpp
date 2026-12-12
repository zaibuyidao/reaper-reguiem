#pragma once
#include "reaper_plugin.h"
#include <string>

namespace media::preview_artwork {
inline bool enabled{};
void update(HWND explorer,const std::wstring& path);
void relayout();
void detach();
#ifdef __linux__
int backgroundColor();
#endif
}
