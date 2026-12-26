#pragma once
#include <cstdint>
#include <vector>

namespace requiem::advanced_solo::input {
enum class InputControlType : uint8_t {
    key,
    mouse_button
};

struct InputControl {
    InputControlType type = InputControlType::key;
    uint16_t code = 0;
};

// Captures keyboard keys and the first five mouse buttons currently held down.
std::vector<InputControl> CaptureHeldInputControls();
bool IsInputControlDown(const InputControl& control);

// Uses the embedded cursor on Windows and an equivalent native cursor on
// macOS/Linux when the host window system makes one available.
void SetCursorFromResource(int resource_id);
void RestoreDefaultCursor();
void ResetCursorResources();
}
