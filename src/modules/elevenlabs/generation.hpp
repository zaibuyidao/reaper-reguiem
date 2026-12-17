#pragma once
#include "client.hpp"
#include "ai_ui.hpp"

namespace media::generation {
template<const eleven::Module& module> struct Tool {
    static void open(HWND owner,bool);
    static int key(MSG*,HWND);
    static void close();
    static void stop();
};
#ifdef REQUIEM_ENABLE_AI_SOUND_GENERATION
using Sound=Tool<eleven::sound>;
#endif
#ifdef REQUIEM_ENABLE_AI_VOICE_GENERATION
using Voice=Tool<eleven::voice>;
#endif
}
