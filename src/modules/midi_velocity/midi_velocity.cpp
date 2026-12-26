#include "midi_velocity.hpp"
#include "reaper_plugin.h"
#include "platform.hpp"

#include <filesystem>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace requiem::midi_velocity {
namespace {

#define MODULE_APIS(X) \
    X(ReaProject*, EnumProjects, (int, char*, int)) \
    X(ReaProject*, GetCurrentProjectInLoadSave, ()) \
    X(ReaProject*, GetItemProjectContext, (MediaItem*)) \
    X(MediaItem*, GetMediaItemTake_Item, (MediaItem_Take*)) \
    X(const char*, GetResourcePath, ()) \
    X(bool, GetSetMediaItemInfo_String, (MediaItem*, const char*, char*, bool)) \
    X(bool, GetUserInputs, (const char*, int, const char*, char*, int)) \
    X(HWND, MIDIEditor_GetActive, ()) \
    X(int, MIDIEditor_GetMode, (HWND)) \
    X(int, MIDIEditor_GetSetting_int, (HWND, const char*)) \
    X(MediaItem_Take*, MIDIEditor_GetTake, (HWND)) \
    X(bool, MIDIEditor_SetSetting_int, (HWND, const char*, int)) \
    X(int, ShowMessageBox, (const char*, const char*, int))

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

constexpr int kMidiEditorSection = 32060;
constexpr int kMinimumVelocity = 1;
constexpr int kMaximumVelocity = 127;
constexpr std::string_view kIniSection = "MIDIEditor";
constexpr std::string_view kIniKey = "DefaultMidiNoteVelocity";

reaper_plugin_info_t* g_rec = nullptr;
int g_action_id = 0;
int g_default_velocity = 0;
bool g_has_saved_velocity = false;
bool g_hook_registered = false;
bool g_project_config_registered = false;
unsigned int g_prune_tick = 0;

using ItemGuidSet = std::unordered_set<std::string>;
std::unordered_map<ReaProject*, ItemGuidSet> g_processed_items;

custom_action_register_t g_action{
    kMidiEditorSection,
    "REQUIEM_SET_DEFAULT_MIDI_NOTE_VELOCITY",
    "Requiem: Set default MIDI note velocity...",
    nullptr
};

bool ParseVelocity(const char* text, int* result)
{
    if (!text || !*text || !result) return false;

    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    while (end && (*end == ' ' || *end == '\t')) ++end;
    if (!end || *end != '\0' || value < kMinimumVelocity
        || value > kMaximumVelocity) {
        return false;
    }

    *result = static_cast<int>(value);
    return true;
}

std::filesystem::path SettingsPath()
{
    const char* resource_path = api.GetResourcePath();
    if (!resource_path || !*resource_path) return {};

    try {
        return std::filesystem::u8path(resource_path) / "Requiem" / "requiem.ini";
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::string_view TrimAsciiWhitespace(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'
        || text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'
        || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

char FoldAsciiCase(char value)
{
    return value >= 'A' && value <= 'Z'
        ? static_cast<char>(value + ('a' - 'A'))
        : value;
}

bool EqualsAsciiInsensitive(std::string_view left, std::string_view right)
{
    if (left.size() != right.size()) return false;
    for (size_t i = 0; i < left.size(); ++i) {
        if (FoldAsciiCase(left[i]) != FoldAsciiCase(right[i])) return false;
    }
    return true;
}

bool ReadTextFile(const std::filesystem::path& path, std::string* text)
{
    if (!text || path.empty()) return false;
    try {
        std::ifstream input(path, std::ios::binary);
        if (!input) return false;
        text->assign(std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>());
        return !input.bad();
    }
    catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}

struct IniValueLocation {
    size_t value_begin = std::string::npos;
    size_t value_end = std::string::npos;
    size_t section_insert = std::string::npos;
    bool section_found = false;
};

IniValueLocation LocateIniVelocity(const std::string& text)
{
    IniValueLocation result;
    bool in_target_section = false;

    for (size_t line_begin = 0; line_begin < text.size();) {
        const size_t newline = text.find('\n', line_begin);
        const size_t next_line = newline == std::string::npos
            ? text.size() : newline + 1;
        size_t line_end = newline == std::string::npos ? text.size() : newline;
        if (line_end > line_begin && text[line_end - 1] == '\r') --line_end;

        std::string_view line(text.data() + line_begin, line_end - line_begin);
        std::string_view trimmed = TrimAsciiWhitespace(line);
        if (line_begin == 0 && trimmed.size() >= 3
            && static_cast<unsigned char>(trimmed[0]) == 0xEF
            && static_cast<unsigned char>(trimmed[1]) == 0xBB
            && static_cast<unsigned char>(trimmed[2]) == 0xBF) {
            trimmed.remove_prefix(3);
            trimmed = TrimAsciiWhitespace(trimmed);
        }

        if (trimmed.size() >= 2 && trimmed.front() == '['
            && trimmed.back() == ']') {
            if (in_target_section) {
                result.section_insert = line_begin;
                return result;
            }

            const std::string_view section = TrimAsciiWhitespace(
                trimmed.substr(1, trimmed.size() - 2));
            in_target_section = EqualsAsciiInsensitive(section, kIniSection);
            if (in_target_section) {
                result.section_found = true;
                result.section_insert = next_line;
            }
        }
        else if (in_target_section) {
            result.section_insert = next_line;
            const size_t equals = trimmed.find('=');
            if (equals != std::string_view::npos
                && EqualsAsciiInsensitive(
                    TrimAsciiWhitespace(trimmed.substr(0, equals)), kIniKey)) {
                const size_t trimmed_offset = static_cast<size_t>(
                    trimmed.data() - line.data());
                size_t value_begin = line_begin + trimmed_offset + equals + 1;
                while (value_begin < line_end
                    && (text[value_begin] == ' ' || text[value_begin] == '\t')) {
                    ++value_begin;
                }
                size_t value_end = line_end;
                while (value_end > value_begin
                    && (text[value_end - 1] == ' ' || text[value_end - 1] == '\t')) {
                    --value_end;
                }
                result.value_begin = value_begin;
                result.value_end = value_end;
                return result;
            }
        }

        line_begin = next_line;
    }

    if (in_target_section) result.section_insert = text.size();
    return result;
}

bool ReadIniVelocity(int* result)
{
    if (!result) return false;
    const auto path = SettingsPath();
    std::string contents;
    if (!ReadTextFile(path, &contents)) return false;

    const IniValueLocation location = LocateIniVelocity(contents);
    if (location.value_begin == std::string::npos
        || location.value_end == std::string::npos) return false;

    const std::string value = contents.substr(
        location.value_begin, location.value_end - location.value_begin);
    return ParseVelocity(value.c_str(), result);
}

bool WriteIniVelocity(int value)
{
    const auto path = SettingsPath();
    if (path.empty()) return false;

    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    std::string contents;
    if (!ReadTextFile(path, &contents) && (std::filesystem::exists(path, error) || error))
        return false;

    const std::string text = std::to_string(value);
    const std::string newline = contents.find("\r\n") != std::string::npos
        ? "\r\n" : "\n";
    const IniValueLocation location = LocateIniVelocity(contents);

    if (location.value_begin != std::string::npos
        && location.value_end != std::string::npos) {
        contents.replace(location.value_begin,
            location.value_end - location.value_begin, text);
    }
    else if (location.section_found) {
        const size_t insert_at = location.section_insert == std::string::npos
            ? contents.size() : location.section_insert;
        std::string line;
        if (insert_at > 0 && contents[insert_at - 1] != '\n') line += newline;
        line += std::string(kIniKey) + "=" + text + newline;
        contents.insert(insert_at, line);
    }
    else {
        if (!contents.empty() && contents.back() != '\n') contents += newline;
        if (!contents.empty()) contents += newline;
        contents += "[" + std::string(kIniSection) + "]" + newline;
        contents += std::string(kIniKey) + "=" + text + newline;
    }

    if (!WriteFileAtomic(path, contents)) {
        return false;
    }

    int saved = 0;
    return ReadIniVelocity(&saved) && saved == value;
}

void LoadSavedVelocity()
{
    int value = 0;
    g_has_saved_velocity = ReadIniVelocity(&value);
    g_default_velocity = g_has_saved_velocity ? value : 0;
}

bool SaveVelocity(int value)
{
    if (!WriteIniVelocity(value)) return false;

    g_default_velocity = value;
    g_has_saved_velocity = true;
    return true;
}

HWND ResolveMidiEditor(HWND action_context)
{
    if (action_context && api.MIDIEditor_GetMode(action_context) >= 0) {
        return action_context;
    }

    return api.MIDIEditor_GetActive();
}

bool SetDefaultVelocity(HWND editor, int requested_velocity)
{
    if (!editor || requested_velocity < kMinimumVelocity
        || requested_velocity > kMaximumVelocity) {
        return false;
    }

    if (api.MIDIEditor_GetSetting_int(editor, "default_note_vel")
        == requested_velocity) {
        return true;
    }

    // Prefer the public API if REAPER makes this setting writable in a future
    // release. In REAPER 7.78 this returns false for default_note_vel.
    if (api.MIDIEditor_SetSetting_int(editor, "default_note_vel", requested_velocity)
        && api.MIDIEditor_GetSetting_int(editor, "default_note_vel") == requested_velocity) {
        return true;
    }

    const int current_velocity =
        api.MIDIEditor_GetSetting_int(editor, "default_note_vel");
    if (current_velocity < kMinimumVelocity
        || current_velocity > kMaximumVelocity) {
        return false;
    }

    if (!TrySetMidiEditorDefaultVelocity(
            editor, current_velocity, requested_velocity)) {
        return false;
    }
    if (api.MIDIEditor_GetSetting_int(editor, "default_note_vel")
        == requested_velocity) {
        return true;
    }

    // A private layout changed after validation. Restore only if the same
    // guarded location still contains the value written above.
    TrySetMidiEditorDefaultVelocity(
        editor, requested_velocity, current_velocity);
    return false;
}

bool IsUsableMidiEditor(HWND editor)
{
    if (!editor) return false;
    return api.MIDIEditor_GetMode(editor) >= 0;
}

void ReportFailure(HWND editor, int requested_velocity)
{
    if (!editor) {
        api.ShowMessageBox(
            "No active MIDI editor was found. Open a MIDI item and run the action again.",
            "Requiem", 0);
        return;
    }

    const int current = api.MIDIEditor_GetSetting_int(editor, "default_note_vel");
    char message[256]{};
    std::snprintf(message, sizeof(message),
        "REAPER did not accept the default MIDI note velocity change.\n"
        "Current value: %d; requested value: %d.",
        current, requested_velocity);
    api.ShowMessageBox(message, "Requiem", 0);
}

struct EditorItemContext {
    ReaProject* project = nullptr;
    std::string item_guid;
};

bool GetEditorItemContext(HWND editor, EditorItemContext* result)
{
    if (!IsUsableMidiEditor(editor) || !result) return false;

    MediaItem_Take* take = api.MIDIEditor_GetTake(editor);
    MediaItem* item = take ? api.GetMediaItemTake_Item(take) : nullptr;
    ReaProject* project = item ? api.GetItemProjectContext(item) : nullptr;
    if (!project || !item) return false;

    char guid[128]{};
    if (!api.GetSetMediaItemInfo_String(item, "GUID", guid, false)
        || !guid[0]) {
        return false;
    }

    result->project = project;
    result->item_guid = guid;
    return true;
}

void MarkEditorItemProcessed(HWND editor)
{
    EditorItemContext context;
    if (GetEditorItemContext(editor, &context)) {
        g_processed_items[context.project].insert(context.item_guid);
    }
}

void PruneClosedProjectStates()
{
    std::unordered_set<ReaProject*> open_projects;
    for (int index = 0;; ++index) {
        ReaProject* project = api.EnumProjects(index, nullptr, 0);
        if (!project) break;
        open_projects.insert(project);
    }

    for (auto it = g_processed_items.begin(); it != g_processed_items.end();) {
        if (open_projects.find(it->first) == open_projects.end()) {
            it = g_processed_items.erase(it);
        } else {
            ++it;
        }
    }
}

void MaintainPerItemDefaultVelocity()
{
    if (++g_prune_tick % 128 == 0) PruneClosedProjectStates();
    if (!g_has_saved_velocity) return;

    HWND editor = api.MIDIEditor_GetActive();
    if (!IsUsableMidiEditor(editor)) return;

    EditorItemContext context;
    if (!GetEditorItemContext(editor, &context)) return;

    ItemGuidSet& processed = g_processed_items[context.project];
    if (processed.find(context.item_guid) != processed.end()) return;

    const int current = api.MIDIEditor_GetSetting_int(editor, "default_note_vel");
    if (current < kMinimumVelocity || current > kMaximumVelocity) return;

    // Mark before attempting the write so each item receives at most one
    // extension write per project-load session, even on an incompatible build.
    processed.insert(context.item_guid);
    if (current != g_default_velocity) {
        SetDefaultVelocity(editor, g_default_velocity);
    }
}

bool IgnoreProjectExtensionLine(
    const char*, ProjectStateContext*, bool, project_config_extension_t*)
{
    return false;
}

void SaveNoProjectExtensionConfig(
    ProjectStateContext*, bool, project_config_extension_t*)
{
}

void BeginLoadProjectState(bool is_undo, project_config_extension_t*)
{
    if (is_undo) return;

    ReaProject* project = api.GetCurrentProjectInLoadSave();
    if (project) {
        g_processed_items.erase(project);
    } else {
        // A new project normally has a current load/save context. Clearing all
        // is the safe fallback if REAPER does not expose it for this callback.
        g_processed_items.clear();
    }
}

project_config_extension_t g_project_config{
    IgnoreProjectExtensionLine,
    SaveNoProjectExtensionConfig,
    BeginLoadProjectState,
    nullptr
};

bool PromptForVelocity(HWND editor)
{
    int initial_value = g_has_saved_velocity ? g_default_velocity : 96;
    if (!g_has_saved_velocity && editor) {
        const int current = api.MIDIEditor_GetSetting_int(editor, "default_note_vel");
        if (current >= kMinimumVelocity && current <= kMaximumVelocity) {
            initial_value = current;
        }
    }

    char input[16]{};
    std::snprintf(input, sizeof(input), "%d", initial_value);
    if (!api.GetUserInputs(
            "Default MIDI note velocity",
            1,
            "Velocity (1-127):",
            input,
            static_cast<int>(sizeof(input)))) {
        return false;
    }

    int requested_velocity = 0;
    if (!ParseVelocity(input, &requested_velocity)) {
        api.ShowMessageBox(
            "Please enter a whole number from 1 to 127.",
            "Requiem", 0);
        return true;
    }

    if (editor) {
        if (!SetDefaultVelocity(editor, requested_velocity)) {
            ReportFailure(editor, requested_velocity);
            return true;
        }
    }

    if (!SaveVelocity(requested_velocity)) {
        api.ShowMessageBox(
            "Requiem could not save the velocity to Requiem/requiem.ini.",
            "Requiem", 0);
        return true;
    }

    // A changed preference starts a fresh per-item pass for all currently open
    // projects. The active item was just updated, so mark only that item done.
    g_processed_items.clear();
    if (editor) MarkEditorItemProcessed(editor);
    return true;
}

bool OnAction(KbdSectionInfo* section, int command, int, int, int, HWND hwnd)
{
    if (!section || section->uniqueID != kMidiEditorSection || command != g_action_id) {
        return false;
    }

    HWND editor = ResolveMidiEditor(hwnd);
    PromptForVelocity(editor);
    return true;
}

} // namespace

bool initialize(reaper_plugin_info_t* rec)
{
    if (!api.Load(rec)) return false;
    g_rec = rec;
    LoadSavedVelocity();
    g_action_id = rec->Register("custom_action", &g_action);
    if (!g_action_id) return false;
    g_hook_registered = rec->Register("hookcommand2", reinterpret_cast<void*>(OnAction)) != 0;
    if (!g_hook_registered) return false;
    g_project_config_registered = rec->Register("projectconfig", &g_project_config) != 0;
    return g_project_config_registered;
}

void service()
{
    MaintainPerItemDefaultVelocity();
}

void shutdown()
{
    if (g_project_config_registered) g_rec->Register("-projectconfig", &g_project_config);
    if (g_hook_registered) g_rec->Register("-hookcommand2", reinterpret_cast<void*>(OnAction));
    if (g_action_id) g_rec->Register("-custom_action", &g_action);

    g_processed_items.clear();
    g_prune_tick = 0;
    g_project_config_registered = false;
    g_hook_registered = false;
    g_has_saved_velocity = false;
    g_default_velocity = 0;
    g_action_id = 0;
    g_rec = nullptr;
}

} // namespace requiem::midi_velocity
