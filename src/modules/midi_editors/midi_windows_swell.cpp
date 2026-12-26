#include "midi_windows_swell.h"

#if defined(REQUIEM_NATIVE_MIDI_SUPPORTED) && !defined(_WIN32)

#include <dlfcn.h>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace requiem::midi_editors {

bool SwellWindows::Load()
{
    using GetApi = void* (*)(const char*);
    auto lookup = reinterpret_cast<GetApi>(dlsym(RTLD_DEFAULT, "SWELLAPI_GetFunc"));
#ifdef __APPLE__
    if (!lookup) {
        // The SWELL SDK's Cocoa module stub obtains the same API provider
        // through NSApplication's delegate.
        const auto send = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend);
        const auto app = send(reinterpret_cast<id>(objc_getClass("NSApplication")), sel_registerName("sharedApplication"));
        const auto delegate = send(app, sel_registerName("delegate"));
        const auto selector = sel_registerName("swellGetAPPAPIFunc");
        const auto responds = reinterpret_cast<BOOL (*)(id, SEL, SEL)>(objc_msgSend);
        if (delegate && responds(delegate, sel_registerName("respondsToSelector:"), selector)) {
            lookup = reinterpret_cast<GetApi (*)(id, SEL)>(objc_msgSend)(delegate, selector);
        }
    }
#endif
    if (!lookup || lookup(nullptr) != reinterpret_cast<void*>(0x100)) return false;
#define MIDI_SWELL_API(name) name = reinterpret_cast<decltype(name)>(lookup(#name)); if (!name) return false
    MIDI_SWELL_API(EnumWindows);
    MIDI_SWELL_API(EnumChildWindows);
    MIDI_SWELL_API(GetParent);
    MIDI_SWELL_API(GetFocus);
    MIDI_SWELL_API(GetForegroundWindow);
    MIDI_SWELL_API(SetForegroundWindow);
    MIDI_SWELL_API(GetWindowLong);
    MIDI_SWELL_API(SetWindowLong);
    MIDI_SWELL_API(SendMessage);
    MIDI_SWELL_API(ShowWindow);
    MIDI_SWELL_API(GetWindowRect);
    MIDI_SWELL_API(SetWindowPos);
    MIDI_SWELL_API(SWELL_GetViewPort);
#undef MIDI_SWELL_API
    return true;
}

} // namespace requiem::midi_editors

#endif
