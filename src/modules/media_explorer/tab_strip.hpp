#pragma once
#include "reaper_plugin.h"
#include "browser_state.hpp"

namespace media::browser_tabs {
int layout(HWND explorer,RECT list,int bar);
int listTop(int top);
void resize(int right);

namespace strip {
using Tooltip=void (*)(const char*,int,int,bool);
bool create(HWND explorer,int (*theme)(const char*,int),Tooltip showTip);
void place(RECT area);
void update();
void redraw();
void destroy();
}
const Session& session();
void select(int index);
void moveTab(int from,int to);
void close(int index);
void add();
void menu(int index,POINT at);
}
