#include "advanced_solo.hpp"
#include "reaper_plugin.h"
#include "input.hpp"
#include "resource.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace requiem::advanced_solo {
namespace {

#define MODULE_APIS(X) \
    X(int, CountMediaItems, (ReaProject*)) \
    X(int, CountSelectedMediaItems, (ReaProject*)) \
    X(int, CountTracks, (ReaProject*)) \
    X(int, CountTrackMediaItems, (MediaTrack*)) \
    X(double, GetCursorPosition, ()) \
    X(MediaItem*, GetItemFromPoint, (int, int, bool, MediaItem_Take**)) \
    X(MediaTrack*, GetMediaItem_Track, (MediaItem*)) \
    X(double, GetMediaItemInfo_Value, (MediaItem*, const char*)) \
    X(void, GetMousePosition, (int*, int*)) \
    X(int, GetPlayState, ()) \
    X(MediaItem*, GetSelectedMediaItem, (ReaProject*, int)) \
    X(MediaTrack*, GetTrack, (ReaProject*, int)) \
    X(MediaTrack*, GetTrackFromPoint, (int, int, int*)) \
    X(MediaItem*, GetTrackMediaItem, (MediaTrack*, int)) \
    X(double, GetMediaTrackInfo_Value, (MediaTrack*, const char*)) \
    X(bool, IsMediaItemSelected, (MediaItem*)) \
    X(void, Main_OnCommand, (int, int)) \
    X(void, PreventUIRefresh, (int)) \
    X(void, SetEditCurPos, (double, bool, bool)) \
    X(bool, SetMediaItemInfo_Value, (MediaItem*, const char*, double)) \
    X(bool, SetMediaTrackInfo_Value, (MediaTrack*, const char*, double)) \
    X(void, UpdateArrange, ())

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

ReaperApi api;

constexpr int kMainSection = 0;
constexpr double kSoloInPlace = 2.0;

reaper_plugin_info_t* g_rec = nullptr;
int g_mouse_action_id = 0;
int g_selected_action_id = 0;
bool g_hook_registered = false;

custom_action_register_t g_mouse_action{
    kMainSection,
    "REQUIEM_HOLD_SOLO_ITEM_UNDER_MOUSE_CURSOR",
    "Requiem: Hold solo item under mouse cursor",
    nullptr
};

custom_action_register_t g_selected_action{
    kMainSection,
    "REQUIEM_HOLD_SOLO_ITEM_FROM_FIRST_SELECTED_ITEM",
    "Requiem: Hold solo item from first selected item",
    nullptr
};

enum class HoldStart {
    MousePosition,
    FirstSelectedItem
};

struct TrackSoloState {
    MediaTrack* track = nullptr;
    double solo = 0.0;
};

struct ItemMuteState {
    MediaItem* item = nullptr;
    double mute = 0.0;
};

struct HoldState {
    bool active = false;
    bool had_target = false;
    double edit_cursor = 0.0;
    std::vector<input::InputControl> held_controls;
    std::vector<TrackSoloState> track_solos;
    std::vector<ItemMuteState> item_mutes;
};

HoldState g_hold;

using CFPreviewStopAllFn = void (*)();
CFPreviewStopAllFn g_cf_preview_stop_all = nullptr;

void SetHoldCursor()
{
    input::SetCursorFromResource(IDC_REQUIEM_SOLO_SPEAKER);
}

void RestoreCursor()
{
    input::RestoreDefaultCursor();
}

bool AnyHeldControlReleased()
{
    if (g_hold.held_controls.empty()) return true;
    return std::any_of(g_hold.held_controls.begin(), g_hold.held_controls.end(),
        [](const input::InputControl& control) {
            return !input::IsInputControlDown(control);
        });
}

void SaveTrackSoloStates()
{
    g_hold.track_solos.clear();
    const int count = api.CountTracks(nullptr);
    g_hold.track_solos.reserve(static_cast<size_t>(count));

    for (int i = 0; i < count; ++i) {
        if (MediaTrack* track = api.GetTrack(nullptr, i)) {
            g_hold.track_solos.push_back({ track, api.GetMediaTrackInfo_Value(track, "I_SOLO") });
        }
    }
}

void RestoreTrackSoloStates()
{
    for (const TrackSoloState& state : g_hold.track_solos) {
        if (state.track) {
            api.SetMediaTrackInfo_Value(state.track, "I_SOLO", state.solo);
        }
    }
}

void ClearAllTrackSolo()
{
    const int count = api.CountTracks(nullptr);
    for (int i = 0; i < count; ++i) {
        if (MediaTrack* track = api.GetTrack(nullptr, i)) {
            api.SetMediaTrackInfo_Value(track, "I_SOLO", 0.0);
        }
    }
}

void SetTrackSolo(MediaTrack* track)
{
    if (track) {
        api.SetMediaTrackInfo_Value(track, "I_SOLO", kSoloInPlace);
        g_hold.had_target = true;
    }
}

void SetItemMute(MediaItem* item, double value)
{
    if (!item) return;

    const double current = api.GetMediaItemInfo_Value(item, "B_MUTE");
    if (current == value) return;

    const auto exists = std::find_if(g_hold.item_mutes.begin(), g_hold.item_mutes.end(),
        [item](const ItemMuteState& state) { return state.item == item; });

    if (exists == g_hold.item_mutes.end()) {
        g_hold.item_mutes.push_back({ item, current });
    }

    api.SetMediaItemInfo_Value(item, "B_MUTE", value);
}

void RestoreItemMuteStates()
{
    for (const ItemMuteState& state : g_hold.item_mutes) {
        if (state.item) {
            api.SetMediaItemInfo_Value(state.item, "B_MUTE", state.mute);
        }
    }
}

void SoloSelectedItems()
{
    ClearAllTrackSolo();

    std::vector<MediaTrack*> tracks;
    const int selected_count = api.CountSelectedMediaItems(nullptr);
    tracks.reserve(static_cast<size_t>(selected_count));

    for (int i = 0; i < selected_count; ++i) {
        MediaItem* item = api.GetSelectedMediaItem(nullptr, i);
        MediaTrack* track = item ? api.GetMediaItem_Track(item) : nullptr;
        if (track && std::find(tracks.begin(), tracks.end(), track) == tracks.end()) {
            tracks.push_back(track);
        }
    }

    for (MediaTrack* track : tracks) {
        SetTrackSolo(track);

        const int item_count = api.CountTrackMediaItems(track);
        for (int i = 0; i < item_count; ++i) {
            MediaItem* item = api.GetTrackMediaItem(track, i);
            SetItemMute(item, api.IsMediaItemSelected(item) ? 0.0 : 1.0);
        }
    }
}

bool GetFirstSelectedItemPosition(double& position)
{
    const int selected_count = api.CountSelectedMediaItems(nullptr);
    if (selected_count <= 0) return false;

    bool found = false;
    for (int i = 0; i < selected_count; ++i) {
        if (MediaItem* item = api.GetSelectedMediaItem(nullptr, i)) {
            const double item_position = api.GetMediaItemInfo_Value(item, "D_POSITION");
            if (!found || item_position < position) {
                position = item_position;
                found = true;
            }
        }
    }
    return found;
}

MediaItem* ItemAtMouse()
{
    int x = 0;
    int y = 0;
    api.GetMousePosition(&x, &y);

    MediaItem_Take* take = nullptr;
    return api.GetItemFromPoint(x, y, true, &take);
}

bool SoloMouseItem()
{
    MediaItem* target = ItemAtMouse();
    MediaTrack* track = target ? api.GetMediaItem_Track(target) : nullptr;
    if (!target || !track) return false;

    SetTrackSolo(track);
    const int item_count = api.CountTrackMediaItems(track);
    for (int i = 0; i < item_count; ++i) {
        MediaItem* item = api.GetTrackMediaItem(track, i);
        SetItemMute(item, item == target ? 0.0 : 1.0);
    }
    return true;
}

MediaTrack* TrackAtMouse()
{
    int x = 0;
    int y = 0;
    api.GetMousePosition(&x, &y);

    MediaItem_Take* take = nullptr;
    if (MediaItem* item = api.GetItemFromPoint(x, y, true, &take)) {
        if (MediaTrack* track = api.GetMediaItem_Track(item)) {
            return track;
        }
    }

    int track_info = 0;
    return api.GetTrackFromPoint(x, y, &track_info);
}

void StopPreviewIfAvailable()
{
    if (g_cf_preview_stop_all) {
        g_cf_preview_stop_all();
    }
}

void FinishHold()
{
    if (!g_hold.active) return;

    api.PreventUIRefresh(1);
    RestoreCursor();
    StopPreviewIfAvailable();
    api.Main_OnCommand(1016, 0);
    RestoreTrackSoloStates();
    RestoreItemMuteStates();
    api.SetEditCurPos(g_hold.edit_cursor, false, false);
    api.UpdateArrange();
    api.PreventUIRefresh(-1);

    g_hold = HoldState{};
}

void HoldTimer()
{
    if (!g_hold.active) return;

    if (AnyHeldControlReleased()) {
        FinishHold();
        return;
    }

    SetHoldCursor();
    api.SetEditCurPos(g_hold.edit_cursor, false, false);
}

void StartHold(HoldStart start)
{
    if (g_hold.active || api.CountMediaItems(nullptr) == 0) return;

    double playback_position = 0.0;
    if (start == HoldStart::FirstSelectedItem
        && !GetFirstSelectedItemPosition(playback_position)) {
        return;
    }

    HoldState next;
    next.held_controls = input::CaptureHeldInputControls();
    if (next.held_controls.empty()) return;

    g_hold = std::move(next);
    g_hold.active = true;
    g_hold.edit_cursor = api.GetCursorPosition();

    api.PreventUIRefresh(1);
    StopPreviewIfAvailable();
    if (api.GetPlayState() != 0) {
        api.Main_OnCommand(1016, 0);
    }

    SaveTrackSoloStates();
    SetHoldCursor();

    const int selected_count = api.CountSelectedMediaItems(nullptr);
    if (start == HoldStart::FirstSelectedItem || selected_count > 0) {
        SoloSelectedItems();
    } else {
        ClearAllTrackSolo();
        if (!SoloMouseItem()) {
            SetTrackSolo(TrackAtMouse());
        }
    }

    if (g_hold.had_target) {
        if (start == HoldStart::FirstSelectedItem) {
            api.SetEditCurPos(playback_position, false, false);
        } else {
            api.Main_OnCommand(40514, 0);
        }
        api.Main_OnCommand(1007, 0);
        api.SetEditCurPos(g_hold.edit_cursor, false, false);
        api.UpdateArrange();
    } else {
        FinishHold();
    }

    api.PreventUIRefresh(-1);
}

bool OnAction(KbdSectionInfo* section, int command, int, int, int, HWND)
{
    if (!section || section->uniqueID != kMainSection) {
        return false;
    }

    if (command == g_mouse_action_id) {
        StartHold(HoldStart::MousePosition);
        return true;
    }
    if (command == g_selected_action_id) {
        StartHold(HoldStart::FirstSelectedItem);
        return true;
    }
    return false;
}

} // namespace

bool initialize(reaper_plugin_info_t* rec)
{
    if (!api.Load(rec)) return false;
    g_rec = rec;
    g_cf_preview_stop_all = reinterpret_cast<CFPreviewStopAllFn>(rec->GetFunc("CF_Preview_StopAll"));

    g_mouse_action_id = rec->Register("custom_action", &g_mouse_action);
    if (!g_mouse_action_id) return false;
    g_selected_action_id = rec->Register("custom_action", &g_selected_action);
    if (!g_selected_action_id) return false;
    g_hook_registered = rec->Register("hookcommand2", reinterpret_cast<void*>(OnAction)) != 0;
    return g_hook_registered;
}

void service()
{
    if (g_hold.active) HoldTimer();
}

void shutdown()
{
    FinishHold();
    if (g_hook_registered)
        g_rec->Register("-hookcommand2", reinterpret_cast<void*>(OnAction));
    if (g_selected_action_id) g_rec->Register("-custom_action", &g_selected_action);
    if (g_mouse_action_id) g_rec->Register("-custom_action", &g_mouse_action);
    input::ResetCursorResources();
    g_hook_registered = false;
    g_selected_action_id = g_mouse_action_id = 0;
    g_cf_preview_stop_all = nullptr;
    g_rec = nullptr;
}

} // namespace requiem::advanced_solo
