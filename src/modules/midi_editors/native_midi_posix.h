#pragma once

#include "native_midi_platform.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && !defined(_WIN32)

#include <sys/mman.h>

namespace requiem::midi_editors {

// Both supported Unix C++ ABIs put two destructor entries before Duplicate().
constexpr size_t kPosixDuplicateIndex = 2;
constexpr size_t kPosixExtendedIndex = 25;

void** MidiSourceVtable(PCM_source& source);
int MidiMemoryProtection(const void* address, size_t size);

} // namespace requiem::midi_editors

#endif
