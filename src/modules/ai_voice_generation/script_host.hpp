#pragma once
#include "voice_script.hpp"
#include "ai_ui.hpp"

namespace media::generation::dialogue {
using namespace eleven::script;
Import loadFile(HWND);
Import selectedRegions();
string insertBatch(const std::vector<eleven::fs::path>&,const eleven::fs::path&,int,const std::vector<eleven::fs::path>&);
int tagMenu(HWND,HWND);
int castMenu(HWND,HWND,const std::vector<string>&,const std::vector<eleven::Voice>&,Cast&);
}
