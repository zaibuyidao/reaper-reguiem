#pragma once
#include "reaper_plugin.h"
#include "database_folders.hpp"

namespace media {
// The caller holds the immutable catalog until native menu tracking ends.
std::wstring chooseDatabaseFolder(HWND button,const requiem::DatabaseFolder& root);
}
