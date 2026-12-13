#pragma once
#include "reaper_plugin.h"
#include <string>
namespace requiem { class RowResolver; }

namespace media::ucs { struct Category; struct SubCategory; }

namespace media::search_tags {
inline constexpr char menuLabel[]="Enable search tags and lock";
bool enabled();
bool filteringUcs();
void toggleEnabled(HWND explorer);
void init(reaper_plugin_info_t* info,requiem::RowResolver& resolver);
void update(HWND explorer);
void relayout();
bool command(WPARAM command);
void submitted();
void filterFolder(HWND explorer,const std::wstring& folder);
void filterUcs(const ucs::Category& category,const ucs::SubCategory* child);
void detach();
void shutdown();
}
