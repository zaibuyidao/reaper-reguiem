#pragma once
#include "library.hpp"
#include "ai_ui.hpp"

namespace media::generation {
eleven::Library library();
unsigned folderRevision();
bool shortcutEnabled(const eleven::Library&);
std::string pickFolder(HWND owner,const std::string& current);
const char* configureFolder(const std::string& path,bool addShortcut);
const char* browse(const std::filesystem::path& path,bool directory);
}
