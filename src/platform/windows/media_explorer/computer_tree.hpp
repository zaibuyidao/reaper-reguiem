#pragma once
#include "options.hpp"
#include <windows.h>
#include <commctrl.h>

namespace media::computer_tree {
constexpr unsigned command=previewPathId+1;
constexpr char key[]="ShowDrivesUnderMyComputer";
inline bool enabled=true;
void init(void* (*getFunc)(const char*));
void update(HWND explorer);
bool notify(const NMHDR& hdr);
void detach();
void shutdown();
}
