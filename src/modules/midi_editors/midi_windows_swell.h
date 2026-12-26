#pragma once

#include "native_midi_platform.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && !defined(_WIN32)

namespace requiem::midi_editors {

struct SwellWindows {
    decltype(&::EnumWindows) EnumWindows = nullptr;
    decltype(&::EnumChildWindows) EnumChildWindows = nullptr;
    decltype(&::GetParent) GetParent = nullptr;
    decltype(&::GetFocus) GetFocus = nullptr;
    decltype(&::GetForegroundWindow) GetForegroundWindow = nullptr;
    decltype(&::SetForegroundWindow) SetForegroundWindow = nullptr;
    decltype(&::GetWindowLong) GetWindowLong = nullptr;
    decltype(&::SetWindowLong) SetWindowLong = nullptr;
    decltype(&::SendMessage) SendMessage = nullptr;
    decltype(&::ShowWindow) ShowWindow = nullptr;
    decltype(&::GetWindowRect) GetWindowRect = nullptr;
    decltype(&::SetWindowPos) SetWindowPos = nullptr;
    decltype(&::SWELL_GetViewPort) SWELL_GetViewPort = nullptr;

    bool Load();
};

} // namespace requiem::midi_editors

#endif
