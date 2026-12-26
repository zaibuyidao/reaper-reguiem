#include "input.hpp"
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

namespace requiem::advanced_solo::input {
namespace {
constexpr uint16_t kKeyboardKeyCount = 128;
constexpr uint16_t kMouseButtonCount = 5;

SEL Selector(const char* name)
{
    return sel_registerName(name);
}

id CocoaClass(const char* name)
{
    return reinterpret_cast<id>(objc_getClass(name));
}

template <typename Result, typename... Args>
Result Send(id receiver, SEL selector, Args... args)
{
    using Function = Result (*)(id, SEL, Args...);
    return reinterpret_cast<Function>(objc_msgSend)(receiver, selector, args...);
}

template <typename... Args>
void SendVoid(id receiver, SEL selector, Args... args)
{
    using Function = void (*)(id, SEL, Args...);
    reinterpret_cast<Function>(objc_msgSend)(receiver, selector, args...);
}
} // namespace

std::vector<InputControl> CaptureHeldInputControls()
{
    std::vector<InputControl> controls;

    for (uint16_t key = 0; key < kKeyboardKeyCount; ++key) {
        if (CGEventSourceKeyState(
            kCGEventSourceStateCombinedSessionState, static_cast<CGKeyCode>(key))) {
            controls.push_back({ InputControlType::key, key });
        }
    }

    for (uint16_t button = 0; button < kMouseButtonCount; ++button) {
        if (CGEventSourceButtonState(
            kCGEventSourceStateCombinedSessionState, static_cast<CGMouseButton>(button))) {
            controls.push_back({ InputControlType::mouse_button, button });
        }
    }
    return controls;
}

bool IsInputControlDown(const InputControl& control)
{
    if (control.type == InputControlType::mouse_button) {
        return control.code < kMouseButtonCount && CGEventSourceButtonState(
            kCGEventSourceStateCombinedSessionState,
            static_cast<CGMouseButton>(control.code));
    }
    return control.code < kKeyboardKeyCount && CGEventSourceKeyState(
        kCGEventSourceStateCombinedSessionState, static_cast<CGKeyCode>(control.code));
}

void SetCursorFromResource(int)
{
    id cursor = Send<id>(CocoaClass("NSCursor"), Selector("pointingHandCursor"));
    if (cursor) SendVoid(cursor, Selector("set"));
}

void RestoreDefaultCursor()
{
    id cursor = Send<id>(CocoaClass("NSCursor"), Selector("arrowCursor"));
    if (cursor) SendVoid(cursor, Selector("set"));
}

void ResetCursorResources()
{
    RestoreDefaultCursor();
}

} // namespace requiem::advanced_solo::input
