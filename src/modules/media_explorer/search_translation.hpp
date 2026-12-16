#pragma once
#include "reaper_plugin.h"
#include <string>

namespace media::translate {
enum class Field { main, similarity };
#ifdef REQUIEM_ENABLE_SEARCH_TRANSLATION
constexpr bool available=true;
constexpr unsigned settingsId=0xe795;
inline bool owns(unsigned id){return id==settingsId;}
void init(reaper_plugin_info_t* info);
bool append(HMENU root);
bool command(HWND owner,unsigned id);
bool shortcut(bool& appendText);
void watchMain(HWND input,bool (*submit)(HWND,bool));
void start(Field field,HWND explorer,HWND input,const std::string& text,bool appendText);
bool polishSimilarity(HWND explorer,HWND input,const std::string& text);
bool busy(Field field);
void tooLong(Field field);
std::string poll(Field field);
void cancel(Field field);
void shutdown();
#else
constexpr bool available=false;
inline bool owns(unsigned){return false;}
inline void init(reaper_plugin_info_t*){}
inline bool append(HMENU){return true;}
inline bool command(HWND,unsigned){return false;}
inline bool shortcut(bool&){return false;}
inline void watchMain(HWND,bool (*)(HWND,bool)){}
inline void start(Field,HWND,HWND,const std::string&,bool){}
inline bool polishSimilarity(HWND,HWND,const std::string&){return false;}
inline bool busy(Field){return false;}
inline void tooLong(Field){}
inline std::string poll(Field){return {};}
inline void cancel(Field){}
inline void shutdown(){}
#endif
}
