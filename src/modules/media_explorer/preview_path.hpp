#pragma once
#include "reaper_plugin.h"
#include <string>
namespace requiem { class RowResolver; }

namespace media::preview_path {
inline bool enabled=true;
void init(void* (*getFunc)(const char*),requiem::RowResolver& rows);
void update(HWND explorer,const std::wstring& path);
void navigate(HWND explorer,const std::wstring& target);
void cancelNavigation();
void openContainingFolder(HWND explorer,const std::wstring& path);
void relayout();
void detach();
#ifdef _WIN32
bool notify(NMHDR* header);
#endif
}
