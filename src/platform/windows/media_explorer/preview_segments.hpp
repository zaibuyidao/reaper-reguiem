#pragma once
#include <windows.h>

namespace preview_segments {
void setMinimum(int milliseconds);
void setFromStart(bool enabled);
void update(HWND explorer,bool enabled);
}
