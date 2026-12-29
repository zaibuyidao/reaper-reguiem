#pragma once
#include "reaper_plugin.h"

namespace media::sidebar {
struct State;
State capture();
void restore(const State& state);
void cancelRestore();
void init(reaper_plugin_info_t* info,const char* resourcePath);
bool columnsReady();
void displayChanged(bool languageChanged);
#ifdef __linux__
const char* secondaryText(HTREEITEM item,const char*& primary);
#endif
void checkColumns(HWND explorer);
void downloadList(HWND explorer);
void update(HWND explorer);
void relayout();
void showSimilarity();
void toggleSavedSearches();
void watchSearchEdit(HWND edit,void (*submit)()=nullptr);
void detach();
void shutdown();
}
