#include "module.hpp"
#include "silence.hpp"
#include "waveform_mask.hpp"

namespace media {
bool startExplorer(reaper_plugin_info_t* info) {
    requiem::WaveformMask::init(info->GetFunc);
    silence::init(info->GetFunc);
    return initialize(info);
}

void stopExplorer() {
    try { shutdown(); }
    catch (...) {} // The silence worker must still be joined before unloading.
    silence::shutdown();
}
}
