#include "input.hpp"
#include <windows.h>
#include <iterator>

namespace requiem::advanced_solo::input {
namespace {
constexpr int kVkDownMask = 0x8000;

HCURSOR g_resource_cursor = nullptr;
int g_resource_cursor_id = 0;
bool g_loaded_resource_cursor = false;

bool IsMouseButtonVirtualKey(int vk)
{
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
        vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

int MouseButtonVirtualKey(uint16_t button)
{
    constexpr int kMouseButtons[] = {
        VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2
    };
    return button < std::size(kMouseButtons) ? kMouseButtons[button] : 0;
}

bool IsVirtualKeyDown(int vk)
{
    return vk != 0 && (GetAsyncKeyState(vk) & kVkDownMask) != 0;
}

HMODULE GetThisDllModule()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&g_resource_cursor),
        &module);
    return module;
}
} // namespace

std::vector<InputControl> CaptureHeldInputControls()
{
    std::vector<InputControl> controls;

    BYTE state[256]{};
    if (GetKeyboardState(state)) {
        for (int vk = 1; vk < 256; ++vk) {
            if ((state[vk] & 0x80) != 0 && !IsMouseButtonVirtualKey(vk)) {
                controls.push_back({
                    InputControlType::key, static_cast<uint16_t>(vk)
                });
            }
        }
    }

    for (uint16_t button = 0; button < 5; ++button) {
        if (IsVirtualKeyDown(MouseButtonVirtualKey(button))) {
            controls.push_back({ InputControlType::mouse_button, button });
        }
    }
    return controls;
}

bool IsInputControlDown(const InputControl& control)
{
    if (control.type == InputControlType::mouse_button) {
        return IsVirtualKeyDown(MouseButtonVirtualKey(control.code));
    }
    return control.code < 256 && IsVirtualKeyDown(static_cast<int>(control.code));
}

void SetCursorFromResource(int resource_id)
{
    if (!g_loaded_resource_cursor || g_resource_cursor_id != resource_id) {
        g_loaded_resource_cursor = true;
        g_resource_cursor_id = resource_id;
        g_resource_cursor = nullptr;

        if (HMODULE module = GetThisDllModule()) {
            g_resource_cursor = LoadCursorW(module, MAKEINTRESOURCEW(resource_id));
        }
    }

    if (g_resource_cursor) {
        SetCursor(g_resource_cursor);
    }
}

void RestoreDefaultCursor()
{
    SetCursor(LoadCursor(nullptr, IDC_ARROW));
}

void ResetCursorResources()
{
    g_resource_cursor = nullptr;
    g_resource_cursor_id = 0;
    g_loaded_resource_cursor = false;
}

} // namespace requiem::advanced_solo::input
