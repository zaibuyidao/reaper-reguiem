#pragma once
#include "audition.hpp"

namespace requiem { class PeakCache; }
namespace media::preview_panel {
void init(void* (*get)(const char*),requiem::PeakCache& cache);
bool artwork();
bool radar();
bool active();
void toggle(unsigned command);
void update(HWND explorer,const std::wstring& path,bool reversed,const audition::Timing& timing);
void relayout();
void detach();
#ifdef __linux__
int backgroundColor();
#endif
}
