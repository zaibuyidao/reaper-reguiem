#pragma once
#include "reaper_plugin.h"

namespace requiem::midi_editors {

#define MODULE_APIS(X) \
    X(int, CountSelectedMediaItems, (ReaProject*)) \
    X(int, DockIsChildOfDock, (HWND, bool*)) \
    X(ReaProject*, EnumProjects, (int, char*, int)) \
    X(MediaItem_Take*, GetActiveTake, (MediaItem*)) \
    X(const char*, GetAppVersion, ()) \
    X(ReaProject*, GetItemProjectContext, (MediaItem*)) \
    X(MediaItem*, GetMediaItemTake_Item, (MediaItem_Take*)) \
    X(PCM_source*, GetMediaItemTake_Source, (MediaItem_Take*)) \
    X(MediaItem*, GetSelectedMediaItem, (ReaProject*, int)) \
    X(void*, GetSetMediaItemTakeInfo, (MediaItem_Take*, const char*, void*)) \
    X(HWND, MIDIEditor_GetActive, ()) \
    X(MediaItem_Take*, MIDIEditor_GetTake, (HWND)) \
    X(bool, MIDIEditor_OnCommand, (HWND, int)) \
    X(void, PCM_Source_Destroy, (PCM_source*)) \
    X(int, ShowMessageBox, (const char*, const char*, int)) \
    X(bool, TakeIsMIDI, (MediaItem_Take*)) \
    X(bool, ValidatePtr2, (ReaProject*, void*, const char*)) \
    X(void*, get_config_var, (const char*, int*))

struct ReaperApi {
#define MEMBER(result, name, args) result (*name) args = nullptr;
    MODULE_APIS(MEMBER)
#undef MEMBER

    bool Load(reaper_plugin_info_t* host)
    {
#define LOAD(result, name, args) \
        name = reinterpret_cast<decltype(name)>(host->GetFunc(#name)); \
        if (!name) return false;
        MODULE_APIS(LOAD)
#undef LOAD
        return true;
    }
};

#undef MODULE_APIS

} // namespace requiem::midi_editors
