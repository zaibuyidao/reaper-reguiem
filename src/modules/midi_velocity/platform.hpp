#pragma once
#include <filesystem>
#include <string>

namespace requiem::midi_velocity {
bool WriteFileAtomic(const std::filesystem::path& path, const std::string& contents);
bool TrySetMidiEditorDefaultVelocity(void* editor, int expected_velocity, int requested_velocity);
}
