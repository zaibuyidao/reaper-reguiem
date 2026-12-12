#pragma once
#include <windows.h>
#include "silence.hpp"

namespace segment_drop {
bool prepare(HWND wave,const std::wstring& path,const silence::Analysis& analysis,silence::Span span,bool reversed);
}
