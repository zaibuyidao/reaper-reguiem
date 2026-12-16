#pragma once
#include "ai_ui.hpp"

namespace media::sound_search {
void showPanel(HWND explorer,bool similarity,bool generate);
void closePanel();
int panelKey(MSG* msg,HWND focus);
void stopPanel();
}
