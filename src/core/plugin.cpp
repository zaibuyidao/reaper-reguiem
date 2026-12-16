#include "module.hpp"
#include "ai_sound_search.hpp"
#include "waveform_mask.hpp"
#include "silence.hpp"

namespace {
reaper_plugin_info_t* host{};
char description[]="REAPER enhancements";
void unload() {
    if(host) host->Register("-timer",reinterpret_cast<void*>(media::service));
    media::sound_search::shutdown();
    host=nullptr;
    media::shutdown();
    silence::shutdown();
}
}
extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(
        REAPER_PLUGIN_HINSTANCE, reaper_plugin_info_t* info) {
    if(!info) { if(host) unload(); return 0; }
    if(host || info->caller_version!=REAPER_PLUGIN_VERSION || !info->GetFunc || !info->Register) return 0;
    try {
        requiem::WaveformMask::init(info->GetFunc);
        silence::init(info->GetFunc);
        if(!media::initialize(info) || !info->Register("timer",reinterpret_cast<void*>(media::service))) {
            unload(); return 0;
        }
        host=info;
        media::sound_search::init(info);
        host->Register("ext_name",description);
        return 1;
    } catch(...) { unload(); return 0; }
}
