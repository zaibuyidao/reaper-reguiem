#pragma once
#include <windows.h>

namespace preview_segments {
void setFromStart(bool enabled);
void update(HWND explorer,bool dragSegments,COLORREF background);
}
