#pragma once
#include "audition.hpp"

namespace requiem { struct Waveform; }
namespace media::overview {
void init(void* (*get)(const char*));
bool update(const std::wstring& path,const requiem::Waveform* wave,bool reversed,audition::Timing timing);
void draw(HWND panel,HDC dc);
void click(HWND panel,int x,int y);
void reset();
}
