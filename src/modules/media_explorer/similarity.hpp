#pragma once
#include "reaper_plugin.h"
#include <string>
#ifdef _WIN32
#include <commctrl.h>
#endif

namespace requiem { class RowResolver; }
namespace media::similarity {
struct State;
#if defined(REQUIEM_ENABLE_SIMILARITY) && defined(REQUIEM_ENABLE_AI_TOOLS)
HWND descriptionBox();
std::string descriptionText();
const char* searchDescription(const std::string& text);
#endif
#ifdef REQUIEM_ENABLE_SIMILARITY
void setAddressResolver(std::wstring (*resolve)());
void capture(State& state,std::wstring& location,std::wstring& address);
void suspend();
bool restore(const State& state,const std::wstring& location,const std::wstring& address);
void finishSwitch();
void releaseTabs();
inline constexpr const char* tabLabel="Similarity";
void init(reaper_plugin_info_t*,const char*,requiem::RowResolver&);
void layout(HWND parent,bool visible,int width,int height,int bar);
void update(HWND explorer);
void detach();
void shutdown();
bool owns(unsigned id);
bool command(HWND explorer,unsigned id);
HMENU submenu(HMENU root);
bool append(HMENU root);
bool handleListNotification(const NMHDR* notification);
#else
// Keep the host's event forwarding independent of the optional module.
inline void setAddressResolver(std::wstring (*)()){}
inline void capture(State&,std::wstring&,std::wstring&){}
inline void suspend(){}
inline bool restore(const State&,const std::wstring&,const std::wstring&){return false;}
inline void finishSwitch(){}
inline void releaseTabs(){}
inline constexpr const char* tabLabel=nullptr;
inline void init(reaper_plugin_info_t*,const char*,requiem::RowResolver&){}
inline void layout(HWND,bool,int,int,int){}
inline void update(HWND){}
inline void detach(){}
inline void shutdown(){}
inline bool owns(unsigned){return false;}
inline bool command(HWND,unsigned){return false;}
inline HMENU submenu(HMENU){return nullptr;}
inline bool append(HMENU){return true;}
inline bool handleListNotification(const NMHDR*){return false;}
#endif
}
