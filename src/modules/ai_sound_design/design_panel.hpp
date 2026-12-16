#pragma once
#include "reaper_plugin.h"

namespace media::sound_design {
void showPanel(HWND explorer,bool similarity);
int panelKey(MSG*,HWND focus);
void closePanel();
void stopPanel();
}
