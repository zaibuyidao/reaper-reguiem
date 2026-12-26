#pragma once

#if (defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__)) && !defined(_M_ARM64EC)) \
 || ((defined(__linux__) || defined(__APPLE__)) && (defined(__x86_64__) || defined(__aarch64__)))
#define REQUIEM_NATIVE_MIDI_SUPPORTED

#include "reaper_plugin.h"

#include <array>
#ifdef _WIN32
#include <span>
#endif

namespace requiem::midi_editors {

enum TimeCallback {
    ProjectToSource,
    SourceToProject,
    SourcePositioning,
    SourceTransform,
    TimeCallbackCount
};

struct NativeSlot {
    void** address = nullptr;
    void* original = nullptr;
};

struct NativeMidiLayout {
    NativeSlot duplicate;
    NativeSlot extended;
    void* trim = nullptr;
#ifdef _WIN32
    std::span<const unsigned char> splitter;
#else
    const void* split_copy_return = nullptr;
#endif
#ifdef __linux__
    size_t item_offset = 0;
    size_t take_offset = 0;
#endif
    std::array<NativeSlot, TimeCallbackCount> time;
};

using NativeModule = REAPER_PLUGIN_HINSTANCE;

NativeModule RetainNativeMidiModule(PCM_source& source);
void ReleaseNativeMidiModule(NativeModule midi);
bool ExchangeFunctionSlot(void** slot, void* expected, void* replacement);

bool ResolveNativeMidiLayout(NativeModule midi, reaper_plugin_info_t& host, PCM_source& source,
    const int* duplication_options, NativeMidiLayout& layout);

} // namespace requiem::midi_editors

#endif
