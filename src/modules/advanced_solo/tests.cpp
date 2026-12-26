#include "advanced_solo.hpp"
#include "input.hpp"
#include "reaper_plugin.h"
#include <cstdlib>
#include <iostream>
#include <string_view>

class MediaTrack { public: double solo; };
class MediaItem { public: MediaTrack* track; double position, mute; bool selected; };

namespace {
using Hook = bool (*)(KbdSectionInfo*, int, int, int, int, HWND);
Hook hook{};
MediaTrack tracks[] = {{0}, {1}};
MediaItem items[] = {{tracks, 7, 1, false}, {tracks, 2, 0, false}, {tracks + 1, 3, 0, false}};
MediaItem* hovered = items;
double cursor = 5, start = -1;
int actions{}, refresh{};
bool held{}, playing{}, speaker{};

void check(bool ok, const char* message)
{
    if (ok) return;
    std::cerr << message << '\n';
    std::exit(1);
}

int registerHook(const char* name, void* data)
{
    const std::string_view op(name);
    if (op == "custom_action") {
        auto* action = static_cast<custom_action_register_t*>(data);
        check(action->uniqueSectionId == 0 && std::string_view(action->name).find("Requiem: ") == 0,
              "Unexpected solo action section or name");
        return ++actions;
    }
    if (op == "-custom_action") --actions;
    else if (op == "hookcommand2") hook = reinterpret_cast<Hook>(data);
    else if (op == "-hookcommand2") hook = nullptr;
    else return 0;
    return 1;
}

void* getFunc(const char* key)
{
    const std::string_view name(key);
#define API(fn, ...) if (name == #fn) return reinterpret_cast<void*>(+[] __VA_ARGS__)
    API(CountMediaItems, (ReaProject*) { return 3; });
    API(CountSelectedMediaItems, (ReaProject*) {
        int n = 0;
        for (auto& item : items) if (item.selected) ++n;
        return n;
    });
    API(GetSelectedMediaItem, (ReaProject*, int i) -> MediaItem* {
        for (auto& item : items) if (item.selected && !i--) return &item;
        return nullptr;
    });
    API(CountTracks, (ReaProject*) { return 2; });
    API(GetTrack, (ReaProject*, int i) { return tracks + i; });
    API(CountTrackMediaItems, (MediaTrack* t) { return t == tracks ? 2 : 1; });
    API(GetTrackMediaItem, (MediaTrack* t, int i) { return items + (t == tracks ? i : 2); });
    API(GetMediaItem_Track, (MediaItem* i) { return i->track; });
    API(GetMediaItemInfo_Value, (MediaItem* i, const char* field) {
        return std::string_view(field) == "D_POSITION" ? i->position : i->mute;
    });
    API(SetMediaItemInfo_Value, (MediaItem* i, const char*, double v) { i->mute = v; return true; });
    API(GetMediaTrackInfo_Value, (MediaTrack* t, const char*) { return t->solo; });
    API(SetMediaTrackInfo_Value, (MediaTrack* t, const char*, double v) { t->solo = v; return true; });
    API(GetMousePosition, (int*, int*) {});
    API(GetItemFromPoint, (int, int, bool, MediaItem_Take**) { return hovered; });
    API(GetTrackFromPoint, (int, int, int*) { return tracks + 1; });
    API(IsMediaItemSelected, (MediaItem* i) { return i->selected; });
    API(GetPlayState, () { return int(playing); });
    API(GetCursorPosition, () { return cursor; });
    API(SetEditCurPos, (double v, bool, bool) { cursor = v; });
    API(Main_OnCommand, (int id, int) {
        if (id == 40514) cursor = 4;
        if (id == 1007) { playing = true; start = cursor; }
        if (id == 1016) playing = false;
    });
    API(PreventUIRefresh, (int count) { refresh += count; });
    API(UpdateArrange, () {});
#undef API
    return nullptr;
}

void restored()
{
    check(!playing && !speaker && cursor == 5 && !refresh, "Transport or cursor not restored");
    check(tracks[0].solo == 0 && tracks[1].solo == 1 && items[0].mute == 1 && !items[1].mute,
          "Track solos or item mutes not restored");
}
}

namespace requiem::advanced_solo::input {
std::vector<InputControl> CaptureHeldInputControls() { return held ? std::vector<InputControl>{{}} : std::vector<InputControl>{}; }
bool IsInputControlDown(const InputControl&) { return held; }
void SetCursorFromResource(int) { speaker = true; }
void RestoreDefaultCursor() { speaker = false; }
void ResetCursorResources() {}
}

int main()
{
    namespace solo = requiem::advanced_solo;
    reaper_plugin_info_t host{REAPER_PLUGIN_VERSION, nullptr, registerHook, getFunc};
    check(solo::initialize(&host) && actions == 2 && hook, "Solo registration failed");
    KbdSectionInfo main{};
    auto run = [&](int action) { check(hook(&main, action, 0, 0, 0, nullptr), "Missing action"); };
    auto release = [] { held = false; solo::service(); restored(); held = true; };
    run(1);
    restored();
    held = true;
    run(2);
    restored();
    run(1);
    solo::service();
    check(playing && speaker && start == 4 && tracks[0].solo == 2 && !tracks[1].solo
          && !items[0].mute && items[1].mute, "Mouse item isolation failed");
    release();
    hovered = nullptr;
    run(1);
    check(playing && tracks[1].solo == 2 && items[0].mute == 1, "Empty track area fallback failed");
    release();
    hovered = items + 2;
    items[0].selected = items[1].selected = true;
    run(1);
    check(start == 4 && tracks[0].solo == 2 && !tracks[1].solo, "Selection did not take precedence");
    release();
    items[2].selected = true;
    run(2);
    check(start == 2 && tracks[0].solo == 2 && tracks[1].solo == 2, "Earliest selected position failed");
    solo::shutdown();
    restored();
    check(!hook && !actions, "Solo callbacks survived shutdown");
}
