#pragma once
#include "reaper_plugin.h"
#include <string>
namespace requiem { class RowResolver; }

namespace media::ucs { struct Category; struct SubCategory; }

namespace media::search_tags {
inline constexpr char menuLabel[]="Enable search tags and lock";
bool enabled();
bool filteringUcs();
std::wstring galleryFilter();
void toggleEnabled(HWND explorer);
void init(reaper_plugin_info_t* info,requiem::RowResolver& resolver);
void update(HWND explorer);
void relayout();
bool command(WPARAM command);
void submitted();
#ifdef REQUIEM_ENABLE_AI_TOOLS
std::string keywords();
bool searchKeywords(HWND explorer,const std::string& text);
#endif
// A temporary list may supply a leading tag independent of the search filters.
struct ResultTag {
    std::wstring label;
    void (*dismiss)(){};
};
void setResultTag(ResultTag tag,bool keepFilters=true);
bool hasResultView();
bool filterMetadata(HWND explorer,int searchField,bool needsPath,
                    const std::wstring& label,const std::wstring& expression);
void filterFolder(HWND explorer,const std::wstring& folder);
void filterUcs(const ucs::Category& category,const ucs::SubCategory* child);
void detach();
void shutdown();
}
