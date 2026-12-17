#pragma once
#include "ai_sound_search.hpp"

namespace media::sound_search {
inline void (*tooltip)(const char*,int,int,bool){};
inline int (*themeColor)(const char*,int){};
bool control();
bool down(int key);
void* hostFunction(const char* name);
HWND activeExplorer();
void topmostButton(HWND window,bool attach);
bool copyText(HWND window,const std::string& value);
namespace chips {
int background();
int foreground();
int accent();
int button();
int buttonText();
bool refreshColors(HWND explorer,unsigned& version);
bool dark();
int mix(int a,int b,int percent);
void pill(HDC dc,RECT r,bool selected,bool over,bool focus);
}
}
