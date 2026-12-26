#include "midi_editors.h"
#include "native_midi_platform.h"

#ifdef REQUIEM_NATIVE_MIDI_SUPPORTED

#include "reaper_api.h"
#ifdef _WIN32
#include <commctrl.h>
#else
#include "midi_windows_swell.h"
#include <unwind.h>
#endif
#ifdef __linux__
#include "native_midi_posix.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace requiem::midi_editors {
namespace {

constexpr int kToggleDocking = 40018;
#ifdef _WIN32
constexpr wchar_t kNativeClass[] = L"REAPERmidieditorwnd";
constexpr UINT_PTR kPeerSubclass = 1;
#endif
constexpr int kDuplicateIntoSamePool = 2;
constexpr char kTitle[] = "Requiem MIDI Editor";
constexpr char kActionId[] = "REQUIEM_OPEN_ADDITIONAL_MIDI_EDITOR_WINDOW";
gaccel_register_t action{{}, "Requiem: Open additional MIDI editor window"};

ReaperApi api;
reaper_plugin_info_t* host = nullptr;
bool hook_registered = false;
bool action_registered = false;
bool native_call_running = false;
#ifdef _WIN32
DWORD editor_thread = 0;
#else
pthread_t editor_thread{};
SwellWindows swell;
#endif
int* duplication_options = nullptr;

using DuplicateProc = PCM_source* (*)(PCM_source*);
using ExtendedProc = int (*)(PCM_source*, int, void*, void*, void*);
using TrimProc = int (*)(PCM_source*, int, int, double, double, double, double);
std::atomic<DuplicateProc> duplicate_original = nullptr;
std::atomic<ExtendedProc> extended_original = nullptr;
std::array<std::atomic<void*>, TimeCallbackCount> time_original{};
TrimProc trim_unpooled_source = nullptr;
#ifdef _WIN32
std::span<const unsigned char> splitter;
#else
const void* split_copy_return = nullptr;
#endif
#ifdef __linux__
size_t item_offset = 0;
size_t take_offset = 0;
#endif

struct FunctionSlot {
    void** slot;
    void* original;
    void* replacement;
};

std::array<FunctionSlot, 6> native_hooks{};
NativeModule hooked_module = nullptr;
void** hooked_table = nullptr;

struct NativeCall {
    NativeCall() { native_call_running = true; }
    ~NativeCall() { native_call_running = false; }
};

using Source = std::unique_ptr<PCM_source, void (*)(PCM_source*)>;

struct Peer {
    Source source;
    ReaProject* project;
    MediaItem* item;
    MediaItem_Take* take;
    GUID take_guid;
    GUID pool_guid;
    PCM_source* original_source;
    HWND window;
    bool closing = false;
#ifdef __linux__
    std::byte* item_field = nullptr;
    std::byte* take_field = nullptr;
#endif
};

std::list<Peer> peers;

bool OnEditorThread()
{
#ifdef _WIN32
    return GetCurrentThreadId() == editor_thread;
#else
    return pthread_equal(pthread_self(), editor_thread);
#endif
}

#ifdef _WIN32
bool IsMidiWindow(HWND window)
{
    wchar_t class_name[64]{};
    return GetClassNameW(window, class_name, static_cast<int>(std::size(class_name))) > 0
        && std::wcscmp(class_name, kNativeClass) == 0;
}
#endif

BOOL CALLBACK CollectMidiWindow(HWND window, LPARAM context)
{
#ifdef _WIN32
    if (IsMidiWindow(window)) {
#endif
        auto& windows = *reinterpret_cast<std::vector<HWND>*>(context);
        windows.push_back(window);
#ifdef _WIN32
    }
#endif
    return TRUE;
}

BOOL CALLBACK CollectThreadWindows(HWND window, LPARAM context)
{
    CollectMidiWindow(window, context);
#ifdef _WIN32
    EnumChildWindows(window, CollectMidiWindow, context);
#else
    swell.EnumChildWindows(window, CollectMidiWindow, context);
#endif
    return TRUE;
}

std::vector<HWND> MidiWindows()
{
    std::vector<HWND> windows;
#ifdef _WIN32
    EnumThreadWindows(GetCurrentThreadId(), CollectThreadWindows,
        reinterpret_cast<LPARAM>(&windows));
#else
    swell.EnumWindows(CollectThreadWindows, reinterpret_cast<LPARAM>(&windows));
#endif
    return windows;
}

PCM_source* MidiSource(MediaItem_Take* take)
{
    auto* source = api.GetMediaItemTake_Source(take);
    while (source) {
        auto* child = source->GetSource();
        if (!child || child == source) return source;
        source = child;
    }
    return nullptr;
}

bool SamePool(PCM_source& a, PCM_source& b)
{
    const GUID empty{};
    GUID first{}, second{};
    return a.Extended(PCM_SOURCE_EXT_GETPOOLEDMIDIID2, &first, nullptr, nullptr) > 0
        && b.Extended(PCM_SOURCE_EXT_GETPOOLEDMIDIID2, &second, nullptr, nullptr) > 0
        && std::memcmp(&first, &empty, sizeof(first)) != 0
        && std::memcmp(&first, &second, sizeof(first)) == 0;
}

int CountPoolEditors(PCM_source* source, GUID& pool, int* references)
{
    const auto extended = extended_original.load(std::memory_order_acquire);
    if (extended(source, PCM_SOURCE_EXT_GETPOOLEDMIDIID2, &pool, references, nullptr) <= 0) return 0;
    const GUID empty{};
    if (std::memcmp(&pool, &empty, sizeof(pool)) == 0) return 0;
    MediaItem* item = nullptr;
    extended(source, PCM_SOURCE_EXT_GETITEMCONTEXT, &item, nullptr, nullptr);
    auto* current_project = item ? nullptr : api.EnumProjects(-1, nullptr, 0);
    return static_cast<int>(std::count_if(peers.begin(), peers.end(), [&](const Peer& peer) {
        if (!peer.source || std::memcmp(&pool, &peer.pool_guid, sizeof(pool)) != 0) return false;
        // The native source may still report its old Item during a close.
        // Validate against the peer's project before following that pointer.
        if (item) return item == peer.item || api.ValidatePtr2(peer.project, item, "MediaItem*");
        return peer.project == current_project;
    }));
}

bool NativeSplitIsCopying()
{
#ifdef _WIN32
    void* frames[64]{};
    const auto count = CaptureStackBackTrace(0, static_cast<DWORD>(std::size(frames)), frames, nullptr);
    const auto begin = reinterpret_cast<uintptr_t>(splitter.data());
    for (unsigned i = 0; i < count; ++i) {
        if (reinterpret_cast<uintptr_t>(frames[i]) - begin < splitter.size()) return true;
    }
    return false;
#else
    if (!split_copy_return) return false;
    struct Search { uintptr_t site; bool found = false; } search{reinterpret_cast<uintptr_t>(split_copy_return)};
    _Unwind_Backtrace([](_Unwind_Context* frame, void* argument) {
        auto& search = *static_cast<Search*>(argument);
        search.found = _Unwind_GetIP(frame) == search.site;
        return search.found ? _URC_END_OF_STACK : _URC_NO_REASON;
    }, &search);
    return search.found;
#endif
}

PCM_source* DuplicateProjectMidiSource(PCM_source* source)
{
    const auto duplicate = duplicate_original.load(std::memory_order_acquire);
    if (!OnEditorThread() || peers.empty()
        || ((*duplication_options & kDuplicateIntoSamePool) && (native_call_running || !NativeSplitIsCopying())))
        return duplicate(source);

    GUID pool{};
    int references = 0;
    const int editors = CountPoolEditors(source, pool, &references);
    auto* copy = duplicate(source);
    // REAPER normally makes a deep copy of an unpooled project source. Native
    // editor states temporarily add references, so correct only a copy whose
    // pool would otherwise have a single user. The original pool stays bound.
    if (copy && editors > 0 && references - editors == 1 && SamePool(*source, *copy)) {
        copy->Extended(PCM_SOURCE_EXT_REMOVEFROMMIDIPOOL, nullptr, nullptr, nullptr);
    }
    return copy;
}

int ExtendedProjectMidiSource(PCM_source* source, int operation, void* first, void* second, void* third)
{
    const auto extended = extended_original.load(std::memory_order_acquire);
    if (!OnEditorThread() || peers.empty()) {
        return extended(source, operation, first, second, third);
    }
    const bool read_count = second && (operation == PCM_SOURCE_EXT_GETPOOLEDMIDIID
        || operation == PCM_SOURCE_EXT_GETPOOLEDMIDIID2);
    const bool trim = operation == PCM_SOURCE_EXT_TRIMITEM && second;
    if (!read_count && !trim) return extended(source, operation, first, second, third);

    GUID pool{};
    int references = 0;
    const int editors = CountPoolEditors(source, pool, &references);
    if (trim && editors > 0 && references - editors == 1) {
        // The SDK dispatcher skips this native trim routine when there is
        // more than one source reference. Extra windows share that trim.
        const auto side = reinterpret_cast<UINT_PTR>(first);
        const auto* bounds = static_cast<const double*>(second);
        return trim_unpooled_source(source, static_cast<int>(side & 3), static_cast<int>(side & 0x80),
            bounds[0], bounds[1], bounds[2], bounds[3]);
    }
    const int result = extended(source, operation, first, second, third);
    if (read_count && result > 0 && editors > 0) {
        auto& count = *static_cast<int*>(second);
        count = std::max(0, count - editors);
    }
    return result;
}

bool PeerContextExists(const Peer& peer);

PCM_source* SourceForTake(PCM_source* source, MediaItem* item, MediaItem_Take* take)
{
    if (!source || !OnEditorThread()) return source;
    for (const auto& peer : peers) {
        if (peer.source.get() == source && peer.item == item && peer.take == take
            && (!peer.closing || PeerContextExists(peer))) {
            return peer.original_source;
        }
    }
    return source;
}

template <TimeCallback Callback, typename... Args>
int CallForTake(PCM_source* source, MediaItem* item, MediaItem_Take* take, Args... args)
{
    using Proc = int (*)(PCM_source*, MediaItem*, MediaItem_Take*, Args...);
    const auto original = reinterpret_cast<Proc>(time_original[Callback].load(std::memory_order_acquire));
    return original(SourceForTake(source, item, take), item, take, args...);
}

void RemoveNativeHooks()
{
    if (!hooked_module) return;
    for (auto it = native_hooks.rbegin(); it != native_hooks.rend(); ++it) {
        ExchangeFunctionSlot(it->slot, it->replacement, it->original);
    }
    native_hooks = {};
#ifdef _WIN32
    splitter = {};
#else
    split_copy_return = nullptr;
#endif
    ReleaseNativeMidiModule(hooked_module);
    hooked_module = nullptr;
    hooked_table = nullptr;
}

bool InstallNativeHooks(PCM_source& source)
{
    void** table = nullptr;
    std::memcpy(&table, &source, sizeof(table));
    if (hooked_module) return hooked_table == table;
    // Look up only an already loaded module. Keep a loader reference for
    // the lifetime of the cached pointers and the installed hooks.
    const auto midi = RetainNativeMidiModule(source);
    if (!midi) return false;
    NativeMidiLayout layout;
    if (!ResolveNativeMidiLayout(midi, *host, source, duplication_options, layout)) {
        ReleaseNativeMidiModule(midi);
        return false;
    }
    // The host validates these calls against the source chain of the Take.
    // A peer has its own editor state, so use the Take's real source for
    // positioning and time conversion while REAPER keeps editing the shared pool.
    const auto hook = [](NativeSlot slot, void* replacement) {
        return FunctionSlot{slot.address, slot.original, replacement};
    };
    const std::array<FunctionSlot, 6> hooks{{
        hook(layout.duplicate, reinterpret_cast<void*>(DuplicateProjectMidiSource)),
        hook(layout.extended, reinterpret_cast<void*>(ExtendedProjectMidiSource)),
        hook(layout.time[ProjectToSource], reinterpret_cast<void*>(CallForTake<ProjectToSource, double*, bool*>)),
        hook(layout.time[SourceToProject], reinterpret_cast<void*>(CallForTake<SourceToProject, double*>)),
        hook(layout.time[SourcePositioning],
            reinterpret_cast<void*>(CallForTake<SourcePositioning, double*, double*, double*, double*, bool*>)),
        hook(layout.time[SourceTransform], reinterpret_cast<void*>(CallForTake<SourceTransform, double*, double*>)),
    }};
    trim_unpooled_source = reinterpret_cast<TrimProc>(layout.trim);
#ifdef _WIN32
    splitter = layout.splitter;
#else
    split_copy_return = layout.split_copy_return;
#endif
#ifdef __linux__
    item_offset = layout.item_offset;
    take_offset = layout.take_offset;
#endif
    duplicate_original.store(reinterpret_cast<DuplicateProc>(layout.duplicate.original), std::memory_order_release);
    extended_original.store(reinterpret_cast<ExtendedProc>(layout.extended.original), std::memory_order_release);
    for (size_t i = 0; i < layout.time.size(); ++i) {
        time_original[i].store(layout.time[i].original, std::memory_order_release);
    }
    for (auto it = hooks.begin(); it != hooks.end(); ++it) {
        if (ExchangeFunctionSlot(it->slot, it->original, it->replacement)) continue;
        while (it != hooks.begin()) {
            --it;
            ExchangeFunctionSlot(it->slot, it->replacement, it->original);
        }
        ReleaseNativeMidiModule(midi);
        return false;
    }
    native_hooks = hooks;
    hooked_module = midi;
    hooked_table = table;
    return true;
}

Source DuplicateEditorSource(PCM_source& source)
{
    // REAPER applies this flag when Duplicate() joins the existing MIDI pool.
    // Restore it before any editor is opened or any native command is run.
    struct RestoreOption {
        int& option;
        const int previous;
        ~RestoreOption() { option = previous; }
    } restore{*duplication_options, *duplication_options};
    *duplication_options |= kDuplicateIntoSamePool;
    return Source(source.Duplicate(), api.PCM_Source_Destroy);
}

bool IsProjectOpen(ReaProject* project)
{
    for (int i = 0; auto* candidate = api.EnumProjects(i, nullptr, 0); ++i) {
        if (candidate == project) return true;
    }
    return false;
}

bool PeerContextExists(const Peer& peer)
{
    if (!peer.source || !IsProjectOpen(peer.project) || !api.ValidatePtr2(peer.project, peer.take, "MediaItem_Take*")) return false;
    const auto* guid = static_cast<const GUID*>(api.GetSetMediaItemTakeInfo(peer.take, "GUID", nullptr));
    return guid && std::memcmp(guid, &peer.take_guid, sizeof(*guid)) == 0
        && api.GetMediaItemTake_Item(peer.take) == peer.item
        && MidiSource(peer.take) == peer.original_source && SamePool(*peer.source, *peer.original_source);
}

#ifdef __linux__
bool CaptureContextFields(Peer& peer)
{
    const auto object = reinterpret_cast<uintptr_t>(peer.source.get());
    auto* item_field = reinterpret_cast<std::byte*>(object + item_offset);
    auto* take_field = reinterpret_cast<std::byte*>(object + take_offset);
    constexpr int data = PROT_READ | PROT_WRITE;
    if (MidiMemoryProtection(item_field, sizeof(peer.item)) != data
        || MidiMemoryProtection(take_field, sizeof(peer.take)) != data
        || std::memcmp(item_field, &peer.item, sizeof(peer.item))
        || std::memcmp(take_field, &peer.take, sizeof(peer.take))) return false;
    peer.item_field = item_field;
    peer.take_field = take_field;
    return true;
}

void DetachInvalidNativeContexts()
{
    // Clearing one context through Extended refreshes every native editor.
    // Clear all invalid contexts first so that refresh cannot follow freed Items.
    MediaItem* item = nullptr;
    MediaItem_Take* take = nullptr;
    for (auto& peer : peers) {
        if (peer.item_field && !PeerContextExists(peer)) {
            std::memcpy(peer.item_field, &item, sizeof(item));
            std::memcpy(peer.take_field, &take, sizeof(take));
            peer.item_field = peer.take_field = nullptr;
        }
    }
}
#endif

#ifdef _WIN32
LRESULT CALLBACK GuardNativeWindow(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
    UINT_PTR subclass, DWORD_PTR data)
{
    auto& peer = *reinterpret_cast<Peer*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, GuardNativeWindow, subclass);
        if (peer.window == window) peer.window = nullptr;
        return DefSubclassProc(window, message, wparam, lparam);
    }
    if (peer.closing) return DefSubclassProc(window, message, wparam, lparam);

    // REAPER can dispatch a paint before its extension timer runs. A peer's
    // native controls must stop using their Take as soon as REAPER removes it.
    if (!PeerContextExists(peer)) {
        if (message == WM_PAINT) ValidateRect(window, nullptr);
        return 0;
    }
    if (message == WM_PARENTNOTIFY && LOWORD(wparam) == WM_CREATE) {
        SetWindowSubclass(reinterpret_cast<HWND>(lparam), GuardNativeWindow, subclass, data);
    }
    if (window == peer.window && (message == WM_CLOSE
        || (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_CLOSE))) {
        return SendMessageW(window, WM_COMMAND, IDCANCEL, 0);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

BOOL CALLBACK RemoveGuard(HWND window, LPARAM context)
{
    DWORD_PTR data = 0;
    if (GetWindowSubclass(window, GuardNativeWindow, kPeerSubclass, &data)
        && data == static_cast<DWORD_PTR>(context)) {
        RemoveWindowSubclass(window, GuardNativeWindow, kPeerSubclass);
    }
    return TRUE;
}

struct ChildGuards {
    Peer* peer;
    bool attached = true;
};

BOOL CALLBACK GuardChild(HWND window, LPARAM context)
{
    auto& guards = *reinterpret_cast<ChildGuards*>(context);
    guards.attached = SetWindowSubclass(window, GuardNativeWindow, kPeerSubclass,
        reinterpret_cast<DWORD_PTR>(guards.peer)) != FALSE;
    return guards.attached;
}

bool AttachGuards(Peer& peer)
{
    ChildGuards guards{&peer};
    const auto context = reinterpret_cast<LPARAM>(&guards);
    if (GuardChild(peer.window, context)) EnumChildWindows(peer.window, GuardChild, context);
    return guards.attached;
}

void RemoveGuards(Peer& peer)
{
    if (!peer.window) return;
    const auto context = reinterpret_cast<LPARAM>(&peer);
    EnumChildWindows(peer.window, RemoveGuard, context);
    RemoveGuard(peer.window, context);
}
#else
struct WindowGuard {
    HWND window;
    Peer* peer;
    WNDPROC original;
};

std::list<WindowGuard> window_guards;
bool AttachGuards(Peer& peer);

auto FindGuard(HWND window)
{
    return std::find_if(window_guards.begin(), window_guards.end(), [=](const WindowGuard& guard) {
        return guard.window == window;
    });
}

LRESULT CALLBACK GuardSwellWindow(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    const auto guard = FindGuard(window);
    if (guard == window_guards.end()) return 0;
    const auto original = guard->original;
    auto& peer = *guard->peer;
    const bool root = window == peer.window;
    if (message == WM_DESTROY) {
        swell.SetWindowLong(window, GWL_WNDPROC, reinterpret_cast<LONG_PTR>(original));
        window_guards.erase(guard);
        if (root) peer.window = nullptr;
        return original(window, message, wparam, lparam);
    }
    if (peer.closing) return original(window, message, wparam, lparam);
    if (!PeerContextExists(peer)) return 0;
#ifdef __linux__
    if (root && (message == WM_CLOSE || (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_CLOSE)
        || (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL))) DetachInvalidNativeContexts();
#endif
    if (root && (message == WM_CLOSE || (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_CLOSE))) {
        return swell.SendMessage(window, WM_COMMAND, IDCANCEL, 0);
    }
    const auto result = original(window, message, wparam, lparam);
    // SWELL controls can be rebuilt by a mode change without parent-create notifications.
    if (root && (message == WM_COMMAND || message == WM_SIZE)) {
        const auto current = FindGuard(window);
        if (current != window_guards.end() && !current->peer->closing) AttachGuards(*current->peer);
    }
    return result;
}

bool AttachSwellGuard(HWND window, Peer& peer, bool required)
{
    const auto current = FindGuard(window);
    if (current != window_guards.end()) return current->peer == &peer;
    const auto original = reinterpret_cast<WNDPROC>(swell.GetWindowLong(window, GWL_WNDPROC));
    if (!original) return !required; // Cocoa controls without a SWELL procedure notify their parent.
    const auto replacement = reinterpret_cast<LONG_PTR>(GuardSwellWindow);
    window_guards.push_back({window, &peer, original});
    swell.SetWindowLong(window, GWL_WNDPROC, replacement);
    if (swell.GetWindowLong(window, GWL_WNDPROC) == replacement) return true;
    window_guards.pop_back();
    return false;
}

bool AttachGuards(Peer& peer)
{
    if (!peer.window || !AttachSwellGuard(peer.window, peer, true)) return false;
    const auto visit = [](HWND child, LPARAM context) -> BOOL {
        return AttachSwellGuard(child, *reinterpret_cast<Peer*>(context), false);
    };
    return swell.EnumChildWindows(peer.window, visit, reinterpret_cast<LPARAM>(&peer));
}

void RemoveGuards(Peer& peer)
{
    for (auto it = window_guards.begin(); it != window_guards.end();) {
        if (it->peer != &peer) { ++it; continue; }
        if (swell.GetWindowLong(it->window, GWL_WNDPROC) == reinterpret_cast<LONG_PTR>(GuardSwellWindow)) {
            swell.SetWindowLong(it->window, GWL_WNDPROC, reinterpret_cast<LONG_PTR>(it->original));
        }
        it = window_guards.erase(it);
    }
}
#endif

void ClosePeer(Peer& peer, bool live_context)
{
    peer.closing = true;
#ifdef __linux__
    DetachInvalidNativeContexts();
#endif
    if (!live_context) {
        peer.source->Extended(PCM_SOURCE_EXT_SETITEMCONTEXT, nullptr, nullptr, nullptr);
    }
    if (peer.window) {
        peer.source->Extended(PCM_SOURCE_EXT_ISOPENEDITOR, reinterpret_cast<void*>(1), nullptr, nullptr);
    }
    // Release while the callbacks can still dereference their Peer.
#ifdef __linux__
    peer.item_field = peer.take_field = nullptr;
#endif
    peer.source.reset();
    RemoveGuards(peer);
}

void OnTimer()
{
    if (native_call_running || !hooked_module) return;
    const NativeCall guard;
    for (auto it = peers.begin(); it != peers.end();) {
        auto& peer = *it;
        const bool live_context = PeerContextExists(peer);
        if (live_context && peer.window) ++it;
        else {
            ClosePeer(peer, live_context);
            it = peers.erase(it);
        }
    }
    if (peers.empty()) RemoveNativeHooks();
}

void Raise(HWND window)
{
#ifdef _WIN32
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window);
#else
    swell.ShowWindow(window, SW_SHOW);
    swell.SetForegroundWindow(window);
#endif
}

void Cascade(HWND window)
{
    if (peers.size() < 2) return;
    RECT bounds{};
#ifdef _WIN32
    if (IsZoomed(window)) return;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetWindowRect(window, &bounds)
        || !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const auto& area = monitor.rcWork;
#else
    if (!swell.GetWindowRect(window, &bounds)) return;
    RECT area{};
    swell.SWELL_GetViewPort(&area, &bounds, true);
#endif
    const auto offset = 28 * static_cast<decltype(bounds.left)>((peers.size() - 1) % 6);
    const auto max_x = std::max(area.left, area.right - (bounds.right - bounds.left));
    const auto max_y = std::max(area.top, area.bottom - (bounds.bottom - bounds.top));
#ifdef _WIN32
    SetWindowPos(window, nullptr, std::clamp(bounds.left + offset, area.left, max_x),
#else
    swell.SetWindowPos(window, nullptr, std::clamp(bounds.left + offset, area.left, max_x),
#endif
        std::clamp(bounds.top + offset, area.top, max_y), 0, 0,
        SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOZORDER);
}

bool OpenEditor(ReaProject* project, MediaItem* item, MediaItem_Take* take)
{
    OnTimer();
    const NativeCall guard;
    const auto before = MidiWindows();
    // Each floating window has separate native editor state and shares the
    // original source's MIDI event pool. The peer is owned by this module.
    auto* original = MidiSource(take);
    const auto* guid = static_cast<const GUID*>(api.GetSetMediaItemTakeInfo(take, "GUID", nullptr));
    if (!original || !guid || !InstallNativeHooks(*original)) return false;
    const GUID take_guid = *guid;
    auto peer = DuplicateEditorSource(*original);
    if (!peer || !SamePool(*peer, *original)) return false;
    GUID pool_guid{};
    peer->Extended(PCM_SOURCE_EXT_GETPOOLEDMIDIID2, &pool_guid, nullptr, nullptr);
    // Native initialization calls the host time helpers before returning the HWND.
    auto& added = peers.emplace_back(Peer{std::move(peer), project, item, take, take_guid, pool_guid, original, nullptr});
    const auto discard = [&] {
        ClosePeer(added, PeerContextExists(added));
        peers.pop_back();
        return false;
    };
    added.source->Extended(PCM_SOURCE_EXT_SETITEMCONTEXT, item, take, nullptr);
#ifdef __linux__
    if (!CaptureContextFields(added)) return discard();
#endif
    if (!SamePool(*added.source, *original)
        || added.source->Extended(PCM_SOURCE_EXT_OPENEDITOR, host->hwnd_main, nullptr, nullptr) <= 0) return discard();

    HWND created = nullptr;
#ifdef _WIN32
    for (HWND window : MidiWindows()) {
        if (std::find(before.begin(), before.end(), window) == before.end()
            && api.MIDIEditor_GetTake(window) == take) {
            if (created) return discard();
            created = window;
        }
    }
#else
    const auto active = api.MIDIEditor_GetActive();
    if (active && std::find(before.begin(), before.end(), active) == before.end()
        && api.MIDIEditor_GetTake(active) == take) created = active;
#endif
    if (!created) return discard();
    added.window = created;
    if (api.DockIsChildOfDock(created, nullptr) >= 0) api.MIDIEditor_OnCommand(created, kToggleDocking);
    if (api.DockIsChildOfDock(created, nullptr) >= 0 || api.MIDIEditor_GetTake(created) != take) return discard();

    Cascade(created);
    if (!AttachGuards(added)) return discard();
    Raise(created);
    return true;
}

MediaItem_Take* TakeFromEditor(HWND context)
{
#ifdef _WIN32
    for (HWND window = context; window && window != host->hwnd_main; window = GetParent(window)) {
        if (GetWindowThreadProcessId(window, nullptr) == editor_thread && IsMidiWindow(window)) {
            return api.MIDIEditor_GetTake(window);
        }
    }
#else
    const auto active = api.MIDIEditor_GetActive();
    for (HWND window = context; window && window != host->hwnd_main; window = swell.GetParent(window)) {
        if (window == active) return api.MIDIEditor_GetTake(window);
        for (const auto& peer : peers) {
            if (peer.window == window && PeerContextExists(peer)) return peer.take;
        }
    }
#endif
    return nullptr;
}

MediaItem_Take* SourceTake(ReaProject* project)
{
#ifdef _WIN32
    if (auto* take = TakeFromEditor(GetFocus())) return take;
    if (auto* take = TakeFromEditor(GetForegroundWindow())) return take;
#else
    if (auto* take = TakeFromEditor(swell.GetFocus())) return take;
    if (auto* take = TakeFromEditor(swell.GetForegroundWindow())) return take;
#endif
    MediaItem_Take* result = nullptr;
    const int count = api.CountSelectedMediaItems(project);
    for (int i = 0; i < count; ++i) {
        auto* take = api.GetActiveTake(api.GetSelectedMediaItem(project, i));
        if (!take || !api.TakeIsMIDI(take)) continue;
        if (result) return nullptr;
        result = take;
    }
    return result;
}

bool OnAction(int command, int)
{
    if (command != action.accel.cmd) return false;
    if (native_call_running) return true;

    auto* project = api.EnumProjects(-1, nullptr, 0);
    auto* take = project ? SourceTake(project) : nullptr;
    if (!take || !api.ValidatePtr2(project, take, "MediaItem_Take*") || !api.TakeIsMIDI(take)) {
        api.ShowMessageBox("Select one MIDI item in the arrange view or run this action from its MIDI editor.",
            kTitle, 0);
        return true;
    }
    auto* item = api.GetMediaItemTake_Item(take);
    if (!item || api.GetItemProjectContext(item) != project || !OpenEditor(project, item, take)) {
        const std::string detail = "Could not open an additional native MIDI editor for this Take.\n\nREAPER "
            + std::string(api.GetAppVersion());
        api.ShowMessageBox(detail.c_str(), kTitle, 0);
    }
    return true;
}

} // namespace

bool initialize(reaper_plugin_info_t* rec)
{
    if (!api.Load(rec)) return false;
#ifndef _WIN32
    if (!swell.Load()) return false;
#endif
    int size = 0;
    duplication_options = static_cast<int*>(api.get_config_var("trimmidionsplit", &size));
    if (!duplication_options || size != sizeof(*duplication_options)) return false;
    host = rec;
#ifdef _WIN32
    editor_thread = GetWindowThreadProcessId(rec->hwnd_main, nullptr);
#else
    editor_thread = pthread_self();
#endif
    hook_registered = host->Register("hookcommand", reinterpret_cast<void*>(OnAction)) != 0;
    if (!hook_registered) return false;
    const int command = host->Register("command_id", const_cast<char*>(kActionId));
    if (command <= 0 || command > 0xffff) return false;
    action.accel.cmd = static_cast<WORD>(command);
    action_registered = host->Register("gaccel_global", &action) != 0;
    return action_registered;
}

void service()
{
    OnTimer();
}

void shutdown()
{
    if (!host) return;
    if (hook_registered) host->Register("-hookcommand", reinterpret_cast<void*>(OnAction));
    if (action_registered) host->Register("-gaccel_global", &action);
    action.accel.cmd = 0;
    for (auto& peer : peers) ClosePeer(peer, PeerContextExists(peer));
    peers.clear();
    RemoveNativeHooks();
    action_registered = hook_registered = false;
    duplication_options = nullptr;
    host = nullptr;
}

} // namespace requiem::midi_editors

#else

namespace requiem::midi_editors {
bool initialize(reaper_plugin_info_t*) { return false; }
void service() {}
void shutdown() {}
} // namespace requiem::midi_editors

#endif
