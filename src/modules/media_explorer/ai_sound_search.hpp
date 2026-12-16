#pragma once
#include "search_translation.hpp"

namespace media::sound_search {
#ifdef REQUIEM_ENABLE_AI_TOOLS
inline constexpr unsigned menuId=0xe796;
inline constexpr unsigned designId=0xe797;
bool owns(unsigned id);
void init(reaper_plugin_info_t*);
void update(HWND explorer);
void detach();
void shutdown();
bool append(HMENU menu);
HMENU submenu(HMENU root);
bool command(HWND explorer,unsigned id);
bool fromEdit(bool similarity);
#else
inline bool owns(unsigned){return false;}
inline void init(reaper_plugin_info_t*){}
inline void update(HWND){}
inline void detach(){}
inline void shutdown(){}
// Without the sound search module, keep the standalone translation settings.
inline bool append(HMENU menu){return translate::append(menu);}
inline HMENU submenu(HMENU){return nullptr;}
inline bool command(HWND,unsigned){return false;}
inline bool fromEdit(bool){return false;}
#endif
}
