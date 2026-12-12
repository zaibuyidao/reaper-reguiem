#pragma once
#include "reaper_plugin.h"
#include <string>

namespace media::preview_path {
inline bool enabled=true;
void init(void* (*getFunc)(const char*));
void update(HWND explorer,const std::wstring& path);
void relayout();
void detach();
#ifdef _WIN32
bool notify(NMHDR* header);
#endif
}
