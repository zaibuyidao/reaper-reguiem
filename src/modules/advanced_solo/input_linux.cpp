#include "input.hpp"
#include <cstdlib>
#include <dlfcn.h>
#include <mutex>

namespace requiem::advanced_solo::input {
namespace {
struct X11Display;
using X11Window = unsigned long;
using X11Cursor = unsigned long;

struct X11InputApi {
    using OpenDisplayFn = X11Display* (*)(const char*);
    using CloseDisplayFn = int (*)(X11Display*);
    using QueryKeymapFn = int (*)(X11Display*, char[32]);
    using DefaultRootWindowFn = X11Window (*)(X11Display*);
    using QueryPointerFn = int (*)(X11Display*, X11Window, X11Window*, X11Window*,
        int*, int*, int*, int*, unsigned int*);
    using CreateFontCursorFn = X11Cursor (*)(X11Display*, unsigned int);
    using DefineCursorFn = int (*)(X11Display*, X11Window, X11Cursor);
    using UndefineCursorFn = int (*)(X11Display*, X11Window);
    using FreeCursorFn = int (*)(X11Display*, X11Cursor);
    using FlushFn = int (*)(X11Display*);

    void* library = nullptr;
    X11Display* display = nullptr;
    bool attempted = false;
    OpenDisplayFn open_display = nullptr;
    CloseDisplayFn close_display = nullptr;
    QueryKeymapFn query_keymap = nullptr;
    DefaultRootWindowFn default_root_window = nullptr;
    QueryPointerFn query_pointer = nullptr;
    CreateFontCursorFn create_font_cursor = nullptr;
    DefineCursorFn define_cursor = nullptr;
    UndefineCursorFn undefine_cursor = nullptr;
    FreeCursorFn free_cursor = nullptr;
    FlushFn flush = nullptr;
    X11Cursor hold_cursor = 0;
    X11Window cursor_window = 0;
};

X11InputApi& X11Api()
{
    static X11InputApi api;
    return api;
}

std::mutex& X11ApiMutex()
{
    static std::mutex mutex;
    return mutex;
}

template <typename Function>
bool LoadX11Function(void* library, const char* name, Function* out)
{
    *out = reinterpret_cast<Function>(dlsym(library, name));
    return *out != nullptr;
}

void MarkX11Unavailable(X11InputApi& api)
{
    if (api.display && api.cursor_window && api.undefine_cursor) {
        api.undefine_cursor(api.display, api.cursor_window);
    }
    if (api.display && api.hold_cursor && api.free_cursor) {
        api.free_cursor(api.display, api.hold_cursor);
    }
    if (api.display && api.close_display) api.close_display(api.display);
    if (api.library) dlclose(api.library);
    api = X11InputApi{};
    api.attempted = true;
}

bool EnsureX11InputApi(X11InputApi& api)
{
    if (!api.attempted) {
        api.attempted = true;
        api.library = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (!api.library) api.library = dlopen("libX11.so", RTLD_LAZY | RTLD_LOCAL);
        if (!api.library
            || !LoadX11Function(api.library, "XOpenDisplay", &api.open_display)
            || !LoadX11Function(api.library, "XCloseDisplay", &api.close_display)
            || !LoadX11Function(api.library, "XQueryKeymap", &api.query_keymap)
            || !LoadX11Function(api.library, "XDefaultRootWindow", &api.default_root_window)
            || !LoadX11Function(api.library, "XQueryPointer", &api.query_pointer)
            || !LoadX11Function(api.library, "XCreateFontCursor", &api.create_font_cursor)
            || !LoadX11Function(api.library, "XDefineCursor", &api.define_cursor)
            || !LoadX11Function(api.library, "XUndefineCursor", &api.undefine_cursor)
            || !LoadX11Function(api.library, "XFreeCursor", &api.free_cursor)
            || !LoadX11Function(api.library, "XFlush", &api.flush)) {
            MarkX11Unavailable(api);
            return false;
        }
    }

    if (!api.open_display || !api.query_keymap || !api.default_root_window || !api.query_pointer) {
        return false;
    }
    if (!api.display) {
        const char* display_name = std::getenv("DISPLAY");
        if (!display_name || !*display_name) return false;
        api.display = api.open_display(nullptr);
    }
    return api.display != nullptr;
}

bool QueryX11Keymap(char keymap[32])
{
    std::lock_guard<std::mutex> lock(X11ApiMutex());
    X11InputApi& api = X11Api();
    return EnsureX11InputApi(api) && api.query_keymap(api.display, keymap) != 0;
}

bool IsX11KeyDown(const char keymap[32], uint16_t key)
{
    return key < 256 &&
        (static_cast<unsigned char>(keymap[key >> 3]) & (1u << (key & 7))) != 0;
}

bool QueryX11ButtonMask(unsigned int* mask)
{
    if (!mask) return false;
    std::lock_guard<std::mutex> lock(X11ApiMutex());
    X11InputApi& api = X11Api();
    if (!EnsureX11InputApi(api)) return false;

    X11Window root_return = 0;
    X11Window child_return = 0;
    int root_x = 0;
    int root_y = 0;
    int win_x = 0;
    int win_y = 0;
    *mask = 0;
    const X11Window root = api.default_root_window(api.display);
    return api.query_pointer(api.display, root, &root_return, &child_return,
        &root_x, &root_y, &win_x, &win_y, mask) != 0;
}

constexpr unsigned int kX11ButtonMasks[] = {
    1u << 8,
    1u << 9,
    1u << 10,
    1u << 11,
    1u << 12
};

X11Window WindowUnderPointer(X11InputApi& api)
{
    X11Window window = api.default_root_window(api.display);
    for (int depth = 0; depth < 32; ++depth) {
        X11Window root_return = 0;
        X11Window child_return = 0;
        int root_x = 0;
        int root_y = 0;
        int win_x = 0;
        int win_y = 0;
        unsigned int mask = 0;
        if (!api.query_pointer(api.display, window, &root_return, &child_return,
                &root_x, &root_y, &win_x, &win_y, &mask)
            || child_return == 0 || child_return == window) {
            break;
        }
        window = child_return;
    }
    return window;
}
} // namespace

std::vector<InputControl> CaptureHeldInputControls()
{
    std::vector<InputControl> controls;

    char keymap[32]{};
    if (QueryX11Keymap(keymap)) {
        for (uint16_t key = 8; key < 256; ++key) {
            if (IsX11KeyDown(keymap, key)) {
                controls.push_back({ InputControlType::key, key });
            }
        }
    }

    unsigned int button_mask = 0;
    if (QueryX11ButtonMask(&button_mask)) {
        for (uint16_t button = 0; button < 5; ++button) {
            if ((button_mask & kX11ButtonMasks[button]) != 0) {
                controls.push_back({ InputControlType::mouse_button, button });
            }
        }
    }
    return controls;
}

bool IsInputControlDown(const InputControl& control)
{
    if (control.type == InputControlType::mouse_button) {
        unsigned int button_mask = 0;
        return control.code < 5 && QueryX11ButtonMask(&button_mask) &&
            (button_mask & kX11ButtonMasks[control.code]) != 0;
    }

    char keymap[32]{};
    return QueryX11Keymap(keymap) && IsX11KeyDown(keymap, control.code);
}

void SetCursorFromResource(int)
{
    std::lock_guard<std::mutex> lock(X11ApiMutex());
    X11InputApi& api = X11Api();
    if (!EnsureX11InputApi(api)) return;

    // XC_hand2 from the core X11 cursor font is a portable visual substitute
    // for the Windows-only embedded speaker cursor.
    constexpr unsigned int kX11HandCursorShape = 60;
    if (!api.hold_cursor) {
        api.hold_cursor = api.create_font_cursor(
            api.display, kX11HandCursorShape);
    }
    if (!api.hold_cursor) return;

    const X11Window window = WindowUnderPointer(api);
    if (!window) return;
    if (api.cursor_window && api.cursor_window != window) {
        api.undefine_cursor(api.display, api.cursor_window);
    }
    api.define_cursor(api.display, window, api.hold_cursor);
    api.cursor_window = window;
    api.flush(api.display);
}

void RestoreDefaultCursor()
{
    std::lock_guard<std::mutex> lock(X11ApiMutex());
    X11InputApi& api = X11Api();
    if (!api.display || !api.cursor_window || !api.undefine_cursor) return;
    api.undefine_cursor(api.display, api.cursor_window);
    api.cursor_window = 0;
    if (api.flush) api.flush(api.display);
}

void ResetCursorResources()
{
    std::lock_guard<std::mutex> lock(X11ApiMutex());
    auto& api = X11Api();
    MarkX11Unavailable(api);
    api.attempted = false;
}

} // namespace requiem::advanced_solo::input
