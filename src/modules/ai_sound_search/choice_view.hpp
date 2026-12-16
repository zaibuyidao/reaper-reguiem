#pragma once
#include "panel.hpp"
#include "choices.hpp"

namespace media::sound_search::chips {
inline ::sound_search::Choices choices;
HWND attach(HWND parent,int id,int rowHeight,void (*changed)(),void (*menu)());
void detach();
void populate(::sound_search::Suggestions rows);
int layout(int width);
void setViewport(int height,int inset);
bool key(int code);
}
