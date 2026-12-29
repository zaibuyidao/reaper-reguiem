#pragma once
#include "reaper_plugin.h"
#include <string>

namespace requiem { class RowResolver; }

namespace media::saved_searches {
inline constexpr char label[]="Save Searches";
void init(reaper_plugin_info_t* info,const char* resourcePath,requiem::RowResolver& rows);
bool enabled();
void toggle();
void open(HWND explorer);
void update(HWND explorer);
void cancelRecall();
void reset();

int count();
int current();
std::wstring title(int index);
std::wstring detail(int index);
void add();
void recall(int index);
void rename(int index);
void remove(int index);
void move(int from,int to);

void layout(HWND parent,bool visible,int width,int height,int bar);
void detach();
void refresh();
}
