#pragma once
#include "reaper_plugin.h"
#include <filesystem>

namespace media::ucs {
bool columnsReady(const std::filesystem::path& ini);
void checkColumns(HWND explorer,const std::filesystem::path& ini,bool tagsEnabled);
}
