#include "core/module_registry.hpp"
#include "media_explorer/module.hpp"
#ifdef REQUIEM_ENABLE_EXPLORER_STARTUP
#include "explorer_startup/explorer_startup.hpp"
#endif
#if defined(REQUIEM_ENABLE_EXPLORER_FRAME) && defined(_WIN32)
#include "explorer_frame/explorer_frame.hpp"
#endif
#ifdef REQUIEM_ENABLE_AI_TOOLS
#include "media_explorer/ai_sound_search.hpp"
#endif
#ifdef REQUIEM_ENABLE_ADVANCED_SOLO
#include "advanced_solo/advanced_solo.hpp"
#endif
#ifdef REQUIEM_ENABLE_MIDI_VELOCITY
#include "midi_velocity/midi_velocity.hpp"
#endif
#ifdef REQUIEM_ENABLE_MIDI_EDITORS
#include "midi_editors/midi_editors.h"
#endif
#include <iterator>

namespace requiem {
const Module modules[] = {
    {media::startExplorer, media::stopExplorer, media::service},
#if defined(REQUIEM_ENABLE_EXPLORER_FRAME) && defined(_WIN32)
    {explorer_frame::initialize, explorer_frame::shutdown,
     [] { explorer_frame::update(media::explorerWindow()); }, Requirement::optional},
#endif
#ifdef REQUIEM_ENABLE_AI_TOOLS
    {[](reaper_plugin_info_t* info) { media::sound_search::init(info); return true; },
     media::sound_search::shutdown},
#endif
#ifdef REQUIEM_ENABLE_ADVANCED_SOLO
    {advanced_solo::initialize, advanced_solo::shutdown, advanced_solo::service, Requirement::optional},
#endif
#ifdef REQUIEM_ENABLE_MIDI_VELOCITY
    {midi_velocity::initialize, midi_velocity::shutdown, midi_velocity::service, Requirement::optional},
#endif
#ifdef REQUIEM_ENABLE_MIDI_EDITORS
    {midi_editors::initialize, midi_editors::shutdown, midi_editors::service, Requirement::optional},
#endif
#ifdef REQUIEM_ENABLE_EXPLORER_STARTUP
    {explorer_startup::initialize, explorer_startup::shutdown, nullptr, Requirement::optional},
#endif
};
const std::size_t moduleCount = std::size(modules);
}
